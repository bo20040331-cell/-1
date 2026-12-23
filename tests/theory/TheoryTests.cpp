// AURORA AI DAW
// SPDX-License-Identifier: AGPL-3.0-only

#include "aurora/theory/Theory.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

using namespace aurora::theory;
using Catch::Approx;

namespace
{
std::vector<Note> melody (std::initializer_list<int> pitches, double each = 1.0)
{
    std::vector<Note> notes;
    double t = 0.0;
    for (int p : pitches)
    {
        notes.push_back ({ p, t, each, 100 });
        t += each;
    }
    return notes;
}

std::string spellAll (std::initializer_list<int> pitches, Key key)
{
    std::string out;
    for (int p : pitches)
        out += (out.empty() ? "" : " ") + spellPitch (p, key);
    return out;
}

std::string degreesOf (const std::vector<Note>& notes, Key key)
{
    std::string out;
    for (const auto& n : notes)
        out += (out.empty() ? "" : " ") + scaleDegree (n.pitch, key);
    return out;
}

constexpr Key cMajor  { 0, Mode::major };
constexpr Key aMajor  { 9, Mode::major };
constexpr Key abMajor { 8, Mode::major };
constexpr Key bMajor  { 11, Mode::major };
constexpr Key gbMajor { 6, Mode::major };   // pitch class 6 major is written F#
constexpr Key cMinorH { 0, Mode::harmonicMinor };
constexpr Key eMinorM { 4, Mode::melodicMinor };
constexpr Key fMinor  { 5, Mode::naturalMinor };
} // namespace

TEST_CASE ("Beats, bars and seconds", "[theory]")
{
    CHECK (beatsPerBar ({ 4, 4 }) == Approx (4.0));
    CHECK (beatsPerBar ({ 3, 4 }) == Approx (3.0));
    CHECK (beatsPerBar ({ 6, 8 }) == Approx (3.0));
    CHECK (beatsPerBar ({ 2, 2 }) == Approx (4.0));

    CHECK (beatsToSeconds (4.0, 120.0) == Approx (2.0));
    CHECK (secondsToBeats (2.0, 90.0) == Approx (3.0));
    CHECK (beatsToSeconds (1.0, 0.0) == 0.0); // no divide by zero

    const auto p = beatsToBarPosition (9.5, { 4, 4 });
    CHECK (p.bar == 3);
    CHECK (p.beat == Approx (2.5));
    CHECK (barPositionToBeats (p, { 4, 4 }) == Approx (9.5));

    const auto first = beatsToBarPosition (0.0, { 3, 4 });
    CHECK (first.bar == 1);
    CHECK (first.beat == Approx (1.0));
    CHECK (barPositionToBeats ({ 2, 1.0 }, { 6, 8 }) == Approx (3.0));

    Clip c;
    c.notes = melody ({ 60, 62 }, 1.5);
    CHECK (clipLengthBeats (c) == Approx (3.0));
    c.lengthBeats = 8.0;
    CHECK (clipLengthBeats (c) == Approx (8.0));
}

TEST_CASE ("Key signatures and key names", "[theory]")
{
    CHECK (keySignatureFifths (cMajor) == 0);
    CHECK (keySignatureFifths (aMajor) == 3);
    CHECK (keySignatureFifths (abMajor) == -4);
    CHECK (keySignatureFifths (gbMajor) == 6);
    CHECK (keySignatureFifths (fMinor) == -4);
    CHECK (keySignatureFifths ({ 3, Mode::naturalMinor }) == -6); // Eb minor, not D# minor

    CHECK (keyName (abMajor) == "Ab major");
    CHECK (keyName (gbMajor) == "F# major");
    CHECK (keyName (bMajor) == "B major");
    CHECK (keyName (fMinor) == "F minor");
    CHECK (keyName ({ 8, Mode::naturalMinor }) == "G# minor");
    CHECK (keyName ({ 10, Mode::harmonicMinor }) == "Bb minor");
    CHECK (keyName ({ 3, Mode::naturalMinor }) == "Eb minor");
}

TEST_CASE ("Spelling follows the key, not a fixed sharp or flat table", "[theory]")
{
    // The same keys on the piano, written differently by key.
    CHECK (spellAll ({ 61, 66, 68 }, aMajor) == "C#4 F#4 G#4");
    CHECK (spellAll ({ 61, 66, 68 }, abMajor) == "Db4 Gb4 Ab4");

    // Scale notes that need an unusual letter.
    CHECK (spellPitch (70, bMajor) == "A#4");
    CHECK (spellPitch (77, gbMajor) == "E#5");      // E#, not F
    CHECK (spellPitch (71, { 3, Mode::naturalMinor }) == "Cb5"); // Eb minor's 6th
    CHECK (spellPitch (59, { 3, Mode::naturalMinor }) == "Cb4"); // octave follows the letter

    // Minor keys raise the 6th and 7th on the same letter.
    CHECK (spellPitch (71, cMinorH) == "B4");       // not Cb
    CHECK (spellPitch (75, eMinorM) == "D#5");      // not Eb
    CHECK (spellPitch (73, eMinorM) == "C#5");
    CHECK (spellPitch (64, fMinor) == "E4");        // raised 7th of F minor, not Fb

    // Chromatic notes: fewest accidentals, then lead-sheet habit.
    CHECK (spellPitchClass (6, cMajor) == "F#");
    CHECK (spellPitchClass (1, abMajor) == "Db");
    CHECK (spellPitchClass (4, abMajor) == "E");    // fewer accidentals than Fb
    CHECK (spellPitchClass (11, { 5, Mode::major }) == "B");  // F major: #4, not Cb
    CHECK (spellPitchClass (1, cMajor) == "Db");    // lead-sheet b2
    CHECK (spellPitchClass (10, aMajor) == "Bb");   // b2 of A, not A#
    CHECK (spellPitchClass (1, { 9, Mode::naturalMinor }) == "C#"); // A minor's raised 3rd

    // Extremes stay in range.
    CHECK (spellPitch (0, cMajor) == "C-1");
    CHECK (spellPitch (127, cMajor) == "G9");
}

TEST_CASE ("Scale degrees", "[theory]")
{
    CHECK (degreesOf (melody ({ 69, 73, 76, 74, 71, 69 }), aMajor) == "1 3 5 4 2 1");
    CHECK (degreesOf (melody ({ 60, 63, 67, 71, 72 }), cMinorH) == "1 3 5 #7 1");
    CHECK (scaleDegree (66, cMajor) == "#4");
    CHECK (scaleDegree (70, cMajor) == "b7");

    // Against the parallel major instead.
    CHECK (degreeFromMajor (63, cMinorH) == "b3");
    CHECK (degreeFromMajor (71, cMinorH) == "7");
    CHECK (degreeFromMajor (68, fMinor) == "b3");
}

TEST_CASE ("Key detection from short phrases", "[theory]")
{
    CHECK_FALSE (detectKey ({}).has_value());

    SECTION ("major phrases in several keys")
    {
        const auto a = detectKey (melody ({ 69, 71, 73, 74, 76, 73, 71, 69 }));
        REQUIRE (a);
        CHECK (a->key == aMajor);

        const auto ab = detectKey (melody ({ 68, 72, 75, 73, 72, 70, 68 }));
        REQUIRE (ab);
        CHECK (ab->key == abMajor);

        const auto b = detectKey (melody ({ 59, 63, 66, 70, 71 }));
        REQUIRE (b);
        CHECK (b->key == bMajor);
    }

    SECTION ("minor phrases, and naming the minor form")
    {
        const auto notes = melody ({ 65, 68, 72, 64, 65 }); // F Ab C E F
        const auto f = detectKey (notes);
        REQUIRE (f);
        CHECK (f->key.tonic == 5);
        CHECK (f->key.isMinor());
        CHECK (refineMinorForm (f->key, notes).mode == Mode::harmonicMinor);

        const auto e = melody ({ 64, 66, 67, 69, 71, 73, 75, 76 }); // E melodic minor up
        const auto est = detectKey (e);
        REQUIRE (est);
        CHECK (est->key.tonic == 4);
        CHECK (refineMinorForm (est->key, e).mode == Mode::melodicMinor);

        const auto natural = melody ({ 57, 60, 64, 62, 60, 59, 57 });
        const auto am = detectKey (natural);
        REQUIRE (am);
        CHECK (am->key == Key { 9, Mode::naturalMinor });
        CHECK (refineMinorForm (am->key, natural).mode == Mode::naturalMinor);
    }

    SECTION ("transposing a phrase moves the key with it")
    {
        const std::initializer_list<int> base { 60, 64, 67, 65, 64, 62, 60 };
        for (int shift = 0; shift < 12; ++shift)
        {
            std::vector<Note> notes;
            double t = 0.0;
            for (int p : base)
            {
                notes.push_back ({ p + shift, t, 1.0, 100 });
                t += 1.0;
            }
            const auto est = detectKey (notes);
            REQUIRE (est);
            CHECK (est->key == Key { shift, Mode::major });
        }
    }

    SECTION ("long notes count more than short ones")
    {
        // A long G and D outweigh a quick C: G major, not C major.
        std::vector<Note> notes { { 67, 0, 3, 100 }, { 71, 3, 1, 100 }, { 74, 4, 3, 100 },
                                  { 72, 7, 0.25, 100 }, { 66, 7.25, 0.75, 100 }, { 67, 8, 4, 100 } };
        const auto est = detectKey (notes);
        REQUIRE (est);
        CHECK (est->key == Key { 7, Mode::major });
        CHECK (est->confidence > 0.0);
        CHECK (est->confidence <= 1.0);
    }
}

TEST_CASE ("Clip validation", "[theory]")
{
    Clip good;
    good.bpm = 96.0;
    good.notes = melody ({ 62, 66, 69 }, 0.5);
    CHECK (validateClip (good).empty());

    Clip bad = good;
    bad.bpm = 10.0;
    bad.timeSignature = { 5, 3 };
    bad.notes[0].pitch = 130;
    bad.notes[1].startBeat = -0.5;
    bad.notes[2].durationBeats = 0.0;
    bad.notes[2].velocity = 0;
    const auto issues = validateClip (bad);

    const auto has = [&] (const std::string& field)
    {
        for (const auto& i : issues)
            if (i.field == field) return true;
        return false;
    };
    CHECK (has ("bpm"));
    CHECK (has ("timeSignature"));
    CHECK (has ("notes[0].pitch"));
    CHECK (has ("notes[1].startBeat"));
    CHECK (has ("notes[2].durationBeats"));
    CHECK (has ("notes[2].velocity"));

    Clip tooLong = good;
    tooLong.lengthBeats = 1.0; // last note ends at 1.5
    REQUIRE (validateClip (tooLong).size() == 1);
    CHECK (validateClip (tooLong)[0].field == "notes[2].durationBeats");
}

TEST_CASE ("Clip JSON is checked before it becomes a clip", "[theory]")
{
    const auto ok = parseClipJson (R"({"bpm":90,"timeSignature":[3,4],"lengthBeats":3,
        "notes":[{"pitch":67,"startBeat":0,"durationBeats":1},
                 {"pitch":71,"startBeat":1,"durationBeats":1,"velocity":80},
                 {"pitch":74,"startBeat":2,"durationBeats":1}]})");
    REQUIRE (ok.clip);
    CHECK (ok.issues.empty());
    CHECK (ok.clip->timeSignature.numerator == 3);
    CHECK (ok.clip->notes.size() == 3);
    CHECK (ok.clip->notes[1].velocity == 80);
    CHECK (ok.clip->notes[0].velocity == 100);

    const auto firstField = [] (const ParsedClip& p) { return p.issues.empty() ? std::string() : p.issues[0].field; };

    // A fractional pitch cannot be a MIDI note.
    const auto frac = parseClipJson (R"({"bpm":100,"notes":[{"pitch":61.25,"startBeat":0,"durationBeats":1}]})");
    CHECK_FALSE (frac.clip);
    CHECK (firstField (frac) == "notes[0].pitch");

    const auto text = parseClipJson (R"({"bpm":"fast","notes":[]})");
    CHECK_FALSE (text.clip);
    CHECK (firstField (text) == "bpm");

    const auto missing = parseClipJson (R"({"bpm":100,"notes":[{"pitch":60,"startBeat":0}]})");
    CHECK_FALSE (missing.clip);
    CHECK (firstField (missing) == "notes[0].durationBeats");

    const auto high = parseClipJson (R"({"bpm":100,"notes":[{"pitch":128,"startBeat":0,"durationBeats":1}]})");
    CHECK_FALSE (high.clip);
    REQUIRE (high.issues.size() == 1); // reported once, not again by validateClip

    CHECK_FALSE (parseClipJson ("not json").clip);
    CHECK_FALSE (parseClipJson ("[1,2,3]").clip);
    CHECK_FALSE (parseClipJson (R"({"bpm":100})").clip);
    CHECK (parseClipJson (R"({"bpm":100,"notes":[]})").clip); // an empty clip is valid
}

TEST_CASE ("Compact text round-trips", "[theory]")
{
    Clip c;
    c.bpm = 87.5;
    c.timeSignature = { 6, 8 };
    c.lengthBeats = 6.0;
    c.notes = { { 64, 0.0, 0.5, 90 }, { 67, 0.5, 0.25, 100 }, { 71, 1.0 / 3.0, 1.0, 127 } };

    const std::string s = toCompactString (c);
    CHECK (s.rfind ("bpm=87.5 ts=6/8 len=6 | 64@0+0.5v90", 0) == 0);

    const auto back = parseCompactClip (s);
    REQUIRE (back.clip);
    CHECK (back.clip->bpm == c.bpm);
    CHECK (back.clip->timeSignature.denominator == 8);
    REQUIRE (back.clip->notes.size() == 3);
    CHECK (back.clip->notes[2].startBeat == c.notes[2].startBeat); // exact, not approximate
    CHECK (toCompactString (*back.clip) == s);

    CHECK_FALSE (parseCompactClip ("bpm=120 ts=4/4 len=0 | 60@0").clip);
    CHECK_FALSE (parseCompactClip ("bpm=120 ts=4/4 len=0 | 300@0+1v100").clip);
    CHECK_FALSE (parseCompactClip ("ts=4/4 | 60@0+1v100").clip);
    CHECK_FALSE (parseCompactClip ("bpm=120 60@0+1v100").clip);
    CHECK (parseCompactClip ("bpm=120 ts=4/4 len=0 |").clip);
}
