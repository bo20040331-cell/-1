// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/theory/SongChords.h"

#include <catch2/catch_test_macros.hpp>

#include <limits>

using namespace aurora::theory;

namespace
{
    void add (std::vector<Note>& notes, double beat, double length, std::initializer_list<int> pitches)
    {
        for (const int p : pitches)
            notes.push_back ({ p, beat, length, 100 });
    }

    std::vector<std::string> names (const SongChords& s)
    {
        std::vector<std::string> out;
        for (const auto& c : s.chords) out.push_back (c.name);
        return out;
    }
}

TEST_CASE ("Song chords: found, named in the key, and merged", "[theory][chords]")
{
    std::vector<Note> notes;
    add (notes, 0, 4, { 40, 64, 67, 71 });        // Em, two bars
    add (notes, 4, 4, { 40, 64, 67, 71 });
    add (notes, 8, 4, { 36, 60, 64, 67, 71 });    // Cmaj7
    add (notes, 12, 2, { 38, 62, 66, 69 });       // D, half a bar
    add (notes, 14, 2, { 47, 59, 63, 66, 69 });   // B7
    add (notes, 16, 4, { 40, 64, 67, 71 });

    const auto song = findSongChords (notes, 4.0);
    REQUIRE (names (song) == std::vector<std::string> { "Em", "Cmaj7", "D", "B7", "Em" });
    CHECK (song.chords[0].endBeat == 8.0);
    CHECK (song.chords[3].startBeat == 14.0);
    REQUIRE (song.key);
    CHECK (keyName (song.key->key) == "E minor");
    CHECK (song.chords[0].roman == "i");
    CHECK (song.chords[3].roman == "V7");
}

TEST_CASE ("Song chords: arpeggios and passing notes", "[theory][chords]")
{
    std::vector<Note> notes;
    for (int i = 0; i < 4; ++i)   // C E G C, one after the other, and a short D
        notes.push_back ({ std::array { 48, 52, 55, 60 }[static_cast<std::size_t> (i)], i * 0.5, 0.5, 100 });
    notes.push_back ({ 62, 1.75, 0.1, 80 });
    CHECK (names (findSongChords (notes, 4.0)) == std::vector<std::string> { "C" });
}

TEST_CASE ("Song chords: a gap, not a guess", "[theory][chords]")
{
    std::vector<Note> notes;
    CHECK (findSongChords (notes, 4.0).chords.empty());

    notes.push_back ({ 60, 0.0, 4.0, 100 });          // one note says no chord
    add (notes, 4, 4, { 60, 61, 62, 63, 64, 65 });    // a cluster neither
    add (notes, 8, 4, { 60, 67 });                    // nor a bare fifth: major or minor?
    CHECK (findSongChords (notes, 4.0).chords.empty());

    // Broken input ends, and changes nothing.
    add (notes, 12, 4, { 60, 64, 67 });
    notes.push_back ({ 200, 0.0, 1.0, 100 });
    notes.push_back ({ 60, 0.0, std::numeric_limits<double>::infinity(), 100 });
    notes.push_back ({ 60, std::numeric_limits<double>::quiet_NaN(), 1.0, 100 });
    const auto song = findSongChords (notes, 4.0);
    REQUIRE (song.chords.size() == 1);
    CHECK (song.chords[0].startBeat == 12.0);
    CHECK (findSongChords (notes, 0.0).chords.empty());
}

TEST_CASE ("Song chords: three beats to the bar are looked at whole", "[theory][chords]")
{
    std::vector<Note> notes;
    add (notes, 0, 3, { 45, 60, 64 });
    add (notes, 3, 3, { 41, 57, 60 });
    const auto song = findSongChords (notes, 3.0);
    REQUIRE (names (song) == std::vector<std::string> { "Am", "F" });
    CHECK (song.chords[1].startBeat == 3.0);
}
