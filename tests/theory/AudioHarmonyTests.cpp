// AURORA AI DAW
// SPDX-License-Identifier: AGPL-3.0-only

#include "aurora/theory/AudioHarmony.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <random>
#include <string>
#include <vector>

using namespace aurora::theory;

namespace
{
constexpr double rate = 44100.0;
constexpr double pi = 3.14159265358979323846;

double hz (int midi) { return 440.0 * std::pow (2.0, (midi - 69) / 12.0); }

/** A strummed chord on every beat: decaying notes with six harmonics, the
    root an octave lower in the bass. Like a keyboard or a clean guitar. */
struct Song
{
    double bpm = 120.0;
    int beatsPerChord = 4;
    std::vector<std::vector<int>> chords;   ///< MIDI notes, lowest first
    double leadInSeconds = 0.0;
};

std::vector<float> render (const Song& song, unsigned seed = 1)
{
    const double beat = 60.0 / song.bpm;
    const double length = song.leadInSeconds + beat * song.beatsPerChord * static_cast<double> (song.chords.size()) + 0.5;
    std::vector<float> out (static_cast<std::size_t> (length * rate), 0.0f);
    std::mt19937 rng (seed);
    std::normal_distribution<float> noise (0.0f, 0.002f);

    for (std::size_t c = 0; c < song.chords.size(); ++c)
    {
        auto notes = song.chords[c];
        notes.push_back (notes.front() - 12);   // bass
        for (int b = 0; b < song.beatsPerChord; ++b)
        {
            const double t0 = song.leadInSeconds + (static_cast<double> (c) * song.beatsPerChord + b) * beat;
            const double accent = b == 0 ? 1.0 : 0.7;
            for (std::size_t n = 0; n < notes.size(); ++n)
            {
                const double f = hz (notes[n]);
                const double strum = 0.008 * static_cast<double> (n);
                const auto start = static_cast<std::size_t> ((t0 + strum) * rate);
                const auto len = static_cast<std::size_t> (beat * rate);
                for (std::size_t i = 0; i < len && start + i < out.size(); ++i)
                {
                    const double t = static_cast<double> (i) / rate;
                    double v = 0.0;
                    for (int h = 1; h <= 6; ++h)
                        v += std::sin (2.0 * pi * f * h * t) / h;
                    out[start + i] += static_cast<float> (0.06 * accent * v * std::exp (-3.0 * t));
                }
            }
        }
    }
    for (auto& s : out)
        s += noise (rng);
    return out;
}

/** Karplus-Strong plucked strings: closer to a real acoustic guitar. */
std::vector<float> pluck (const std::vector<std::vector<int>>& chords, double secondsPerChord)
{
    std::vector<float> out (static_cast<std::size_t> ((secondsPerChord * chords.size() + 0.5) * rate), 0.0f);
    std::mt19937 rng (7);
    std::uniform_real_distribution<float> uni (-1.0f, 1.0f);
    for (std::size_t c = 0; c < chords.size(); ++c)
        for (int strum = 0; strum < 2; ++strum)
            for (std::size_t n = 0; n < chords[c].size(); ++n)
            {
                const auto period = static_cast<std::size_t> (rate / hz (chords[c][n]));
                std::vector<float> line (period);
                for (auto& v : line) v = uni (rng);
                const auto start = static_cast<std::size_t> ((c * secondsPerChord + strum * secondsPerChord / 2 + 0.012 * n) * rate);
                const auto len = static_cast<std::size_t> (secondsPerChord / 2 * rate);
                for (std::size_t i = 0; i < len && start + i < out.size(); ++i)
                {
                    const std::size_t j = i % period;
                    const float y = 0.498f * (line[j] + line[(j + 1) % period]);
                    out[start + i] += 0.15f * line[j];
                    line[j] = y;
                }
            }
    return out;
}

/** Chord names, leaving out the silent tail after the last chord rings out. */
std::string names (const HarmonyAnalysis& a)
{
    auto chords = a.chords;
    if (chords.size() > 1 && chords.back().noChord)
        chords.pop_back();
    std::string s;
    for (const auto& c : chords)
        s += (s.empty() ? "" : " ") + c.name;
    return s;
}

std::string romans (const HarmonyAnalysis& a)
{
    std::string s;
    for (const auto& c : a.chords)
        if (! c.noChord)
            s += (s.empty() ? "" : " ") + c.roman;
    return s;
}

// Triads, close voicing around middle C.
const std::vector<int> C  { 60, 64, 67 }, Am { 57, 60, 64 }, F { 53, 57, 60 }, G { 55, 59, 62 };
} // namespace

TEST_CASE ("Hearing: C Am F G is heard as C major with the right chords and tempo", "[theory][hear]")
{
    Song song;
    song.bpm = 120.0;
    song.chords = { C, Am, F, G, C, Am, F, G };
    const auto audio = render (song);
    HarmonyOptions triads;
    triads.allowSevenths = false;
    const auto a = analyseHarmony (audio.data(), audio.size(), rate, triads);

    REQUIRE (a.key);
    CHECK (keyName (a.key->key) == "C major");
    CHECK (names (a) == "C Am F G C Am F G");
    CHECK (romans (a) == "I vi IV V I vi IV V");
    CHECK (a.bpm == Catch::Approx (120.0).margin (3.0));
    // Changes land within a quarter beat of the bar lines.
    REQUIRE (a.chords.size() >= 8);
    for (std::size_t i = 1; i < 8; ++i)
        CHECK (a.chords[i].startSeconds == Catch::Approx (2.0 * static_cast<double> (i)).margin (0.15));
    REQUIRE (a.chroma.size() == 12);
}

TEST_CASE ("Hearing: flat keys are spelled with flats", "[theory][hear]")
{
    Song song;
    song.bpm = 96.0;
    song.chords = { { 63, 67, 70 }, { 60, 63, 67 }, { 56, 60, 63 }, { 58, 62, 65 }, { 63, 67, 70 } };   // Eb Cm Ab Bb Eb
    const auto audio = render (song);
    HarmonyOptions triads;
    triads.allowSevenths = false;
    const auto a = analyseHarmony (audio.data(), audio.size(), rate, triads);

    REQUIRE (a.key);
    CHECK (keyName (a.key->key) == "Eb major");
    CHECK (names (a) == "Eb Cm Ab Bb Eb");
    CHECK (romans (a) == "I vi IV V I");
    CHECK (a.bpm == Catch::Approx (96.0).margin (3.0));
}

TEST_CASE ("Hearing: a minor key with its dominant seventh", "[theory][hear]")
{
    Song song;
    song.bpm = 100.0;
    // Am Dm E7 Am: the G# is the raised 7th of A minor.
    song.chords = { Am, { 62, 65, 69 }, { 56, 59, 62, 64 }, Am };
    const auto audio = render (song);
    const auto a = analyseHarmony (audio.data(), audio.size(), rate);

    REQUIRE (a.key);
    CHECK (keyName (a.key->key) == "A minor");
    CHECK (names (a) == "Am Dm E7 Am");
    CHECK (romans (a) == "i iv V7 i");
}

TEST_CASE ("Hearing: silence and leading silence are no chord, not a guess", "[theory][hear]")
{
    std::vector<float> quiet (static_cast<std::size_t> (3.0 * rate), 0.0f);
    const auto none = analyseHarmony (quiet.data(), quiet.size(), rate);
    CHECK_FALSE (none.key);
    REQUIRE (none.chords.size() == 1);
    CHECK (none.chords[0].noChord);
    CHECK (none.chords[0].name == "N.C.");
    CHECK (none.bpm == 0.0);

    Song song;
    song.leadInSeconds = 2.0;
    song.chords = { G, C };
    const auto audio = render (song);
    HarmonyOptions triads;
    triads.allowSevenths = false;
    const auto a = analyseHarmony (audio.data(), audio.size(), rate, triads);
    CHECK (names (a) == "N.C. G C");
    REQUIRE (a.chords.size() >= 3);
    CHECK (a.chords[1].startSeconds == Catch::Approx (2.0).margin (0.15));

    CHECK (analyseHarmony (nullptr, 0, rate).chords.empty());
    CHECK (analyseHarmony (quiet.data(), quiet.size(), 0.0).chords.empty());
}

TEST_CASE ("Hearing: plucked strings, like an acoustic guitar", "[theory][hear]")
{
    // C G Am F, two strums per chord, guitar-like voicings.
    const auto audio = pluck ({ { 48, 52, 55, 60, 64 }, { 43, 47, 50, 55, 59, 67 }, { 45, 52, 57, 60, 64 }, { 41, 48, 53, 57, 60, 65 } }, 2.0);
    HarmonyOptions triads;
    triads.allowSevenths = false;
    const auto a = analyseHarmony (audio.data(), audio.size(), rate, triads);
    REQUIRE (a.key);
    CHECK (keyName (a.key->key) == "C major");
    CHECK (names (a) == "C G Am F");
}

TEST_CASE ("Chord names and roman numerals follow the key", "[theory][hear]")
{
    const Key cMajor { 0, Mode::major };
    const Key fMajor { 5, Mode::major };
    CHECK (chordName (7, ChordQuality::dominant7, cMajor) == "G7");
    CHECK (chordRoman (7, ChordQuality::dominant7, cMajor) == "V7");
    CHECK (chordName (10, ChordQuality::major, cMajor) == "Bb");
    CHECK (chordRoman (10, ChordQuality::major, cMajor) == "bVII");
    CHECK (chordName (3, ChordQuality::major7, fMajor) == "Ebmaj7");
    CHECK (chordRoman (3, ChordQuality::major7, fMajor) == "bVIImaj7");
    CHECK (chordRoman (7, ChordQuality::minor7, fMajor) == "ii7");
    CHECK (chordRoman (2, ChordQuality::minor, fMajor) == "vi");
}
