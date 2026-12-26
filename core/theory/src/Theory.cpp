// AURORA AI DAW
// SPDX-License-Identifier: AGPL-3.0-only

#include "aurora/theory/Theory.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <functional>
#include <iomanip>
#include <locale>
#include <optional>
#include <sstream>

namespace aurora::theory
{
namespace
{
constexpr int mod (int a, int m) noexcept { return ((a % m) + m) % m; }

constexpr int floorDiv (int a, int b) noexcept
{
    return a / b - ((a % b != 0) && ((a < 0) != (b < 0)) ? 1 : 0);
}

// Letters C D E F G A B and their natural pitch classes.
constexpr std::array<char, 7> letters { 'C', 'D', 'E', 'F', 'G', 'A', 'B' };
constexpr std::array<int, 7>  letterPc { 0, 2, 4, 5, 7, 9, 11 };

constexpr std::array<int, 7> majorSteps        { 0, 2, 4, 5, 7, 9, 11 };
constexpr std::array<int, 7> naturalMinorSteps { 0, 2, 3, 5, 7, 8, 10 };

std::array<int, 7> scaleSteps (Mode m) noexcept
{
    switch (m)
    {
        case Mode::major:         return majorSteps;
        case Mode::naturalMinor:  return naturalMinorSteps;
        case Mode::harmonicMinor: return { 0, 2, 3, 5, 7, 8, 11 };
        case Mode::melodicMinor:  return { 0, 2, 3, 5, 7, 9, 11 };
    }
    return majorSteps;
}

/** Letter index (0 = C) of the tonic, chosen to match keySignatureFifths. */
int tonicLetterIndex (Key k) noexcept
{
    // Along the circle of fifths F C G D A E B, a major tonic sits one step
    // right of the signature count and a minor tonic four steps right.
    static constexpr std::array<int, 7> fifthsOrder { 3, 0, 4, 1, 5, 2, 6 }; // F C G D A E B
    const int step = keySignatureFifths (k) + (k.isMinor() ? 4 : 1);
    return fifthsOrder[static_cast<std::size_t> (mod (step, 7))];
}

std::string accidentalText (int acc)
{
    if (acc > 0) return std::string (static_cast<std::size_t> (acc), '#');
    if (acc < 0) return std::string (static_cast<std::size_t> (-acc), 'b');
    return {};
}

struct Spelling
{
    int letter = 0;      ///< index into letters
    int accidental = 0;  ///< -2..2
};

/** Accidental that takes the letter to the pitch class, in -6..5. */
int accidentalFor (int letter, int pitchClass) noexcept
{
    int a = mod (pitchClass - letterPc[static_cast<std::size_t> (letter)], 12);
    return a > 6 ? a - 12 : a;
}

/** Fallback spelling with no key context: sharps or flats by preference. */
Spelling plainSpelling (int pc, bool preferSharps) noexcept
{
    for (int l = 0; l < 7; ++l)
        if (letterPc[static_cast<std::size_t> (l)] == pc)
            return { l, 0 };

    for (int l = 0; l < 7; ++l)
        if (mod (letterPc[static_cast<std::size_t> (l)] + (preferSharps ? 1 : -1), 12) == pc)
            return { l, preferSharps ? 1 : -1 };

    return { 0, 0 };
}

Spelling spell (int pc, Key key) noexcept
{
    pc = mod (pc, 12);
    const int interval   = mod (pc - key.tonic, 12);
    const int tonicLetter = tonicLetterIndex (key);
    const auto steps     = scaleSteps (key.mode);

    const auto onDegree = [&] (int degree) -> Spelling
    {
        const int letter = (tonicLetter + degree) % 7;
        return { letter, accidentalFor (letter, pc) };
    };

    // In the scale: the degree's own letter.
    for (int d = 0; d < 7; ++d)
        if (steps[static_cast<std::size_t> (d)] == interval)
            return onDegree (d);

    // Minor keys raise their 6th and 7th on the same letter (G# in A minor).
    if (key.isMinor() && (interval == 9 || interval == 11))
        return onDegree (interval == 9 ? 5 : 6);

    // Other chromatic notes: the raised degree below or the lowered degree
    // above, whichever needs fewer accidentals (E in Ab major, not Fb). On a
    // tie, the usual lead-sheet names: b2 b3 #4 b6 b7 in major, b2 #3 #4 in
    // minor (C major: Db Eb F# Ab Bb).
    std::optional<Spelling> raised, lowered;
    for (int d = 0; d < 7; ++d)
    {
        const int step = steps[static_cast<std::size_t> (d)];
        if (mod (interval - 1, 12) == step) raised = onDegree (d);
        if (mod (interval + 1, 12) == step) lowered = onDegree (d);
    }
    const auto simple = [] (const std::optional<Spelling>& o) { return o && std::abs (o->accidental) <= 2; };
    if (simple (raised) && simple (lowered))
    {
        const int r = std::abs (raised->accidental), l = std::abs (lowered->accidental);
        if (r != l) return r < l ? *raised : *lowered;
        const bool preferRaised = key.isMinor() ? (interval == 4 || interval == 6) : interval == 6;
        return preferRaised ? *raised : *lowered;
    }
    if (simple (raised)) return *raised;
    if (simple (lowered)) return *lowered;

    return plainSpelling (pc, keySignatureFifths (key) >= 0);
}

std::string degreeLabel (int midiPitch, Key key, const std::array<int, 7>& reference)
{
    const auto s = spell (midiPitch, key);
    const int degree = mod (s.letter - tonicLetterIndex (key), 7);
    const int interval = mod (midiPitch - key.tonic, 12);
    int diff = interval - reference[static_cast<std::size_t> (degree)];
    if (diff > 6) diff -= 12;
    if (diff < -6) diff += 12;
    return accidentalText (diff) + std::to_string (degree + 1);
}

//------------------------------------------------------------------------------
// Number formatting that reads back exactly

std::string formatNumber (double v)
{
    // Older macOS has no std::to_chars/from_chars for floating point.
    std::string text;
    for (int digits = 6; digits <= 17; ++digits)
    {
        std::ostringstream out;
        out.imbue (std::locale::classic());
        out << std::setprecision (digits) << v;
        text = out.str();

        std::istringstream in (text);
        in.imbue (std::locale::classic());
        double back = 0.0;
        if (in >> back && std::equal_to<> {} (back, v))
            break;
    }
    return text;
}

bool isFiniteNumber (double v) noexcept { return std::isfinite (v); }

} // namespace

//==============================================================================

double beatsPerBar (const TimeSignature& ts) noexcept
{
    if (ts.denominator <= 0)
        return 0.0;
    return ts.numerator * 4.0 / ts.denominator;
}

double beatsToSeconds (double beats, double bpm) noexcept
{
    return bpm > 0.0 ? beats * 60.0 / bpm : 0.0;
}

double secondsToBeats (double seconds, double bpm) noexcept
{
    return seconds * bpm / 60.0;
}

BarPosition beatsToBarPosition (double beats, const TimeSignature& ts) noexcept
{
    const double perBar = beatsPerBar (ts);
    if (perBar <= 0.0)
        return {};

    const double bars = std::floor (beats / perBar);
    return { static_cast<int> (bars) + 1, beats - bars * perBar + 1.0 };
}

double barPositionToBeats (BarPosition p, const TimeSignature& ts) noexcept
{
    return (p.bar - 1) * beatsPerBar (ts) + (p.beat - 1.0);
}

double clipLengthBeats (const Clip& c) noexcept
{
    if (c.lengthBeats > 0.0)
        return c.lengthBeats;

    double end = 0.0;
    for (const auto& n : c.notes)
        end = std::max (end, n.startBeat + n.durationBeats);
    return end;
}

//==============================================================================

int keySignatureFifths (Key k) noexcept
{
    // Fifths for each major tonic pitch class, C..B.
    static constexpr std::array<int, 12> majorFifths { 0, -5, 2, -3, 4, -1, 6, 1, -4, 3, -2, 5 };
    const int majorTonic = k.isMinor() ? mod (k.tonic + 3, 12) : mod (k.tonic, 12);
    int f = majorFifths[static_cast<std::size_t> (majorTonic)];
    if (k.isMinor() && f == 6)
        f = -6; // Eb minor rather than D# minor
    return f;
}

std::string keyName (Key k)
{
    const int letter = tonicLetterIndex (k);
    const int acc = accidentalFor (letter, mod (k.tonic, 12));
    return std::string (1, letters[static_cast<std::size_t> (letter)]) + accidentalText (acc)
         + (k.isMinor() ? " minor" : " major");
}

std::string spellPitchClass (int pitchClass, Key key)
{
    const auto s = spell (pitchClass, key);
    return std::string (1, letters[static_cast<std::size_t> (s.letter)]) + accidentalText (s.accidental);
}

std::string spellPitch (int midiPitch, Key key)
{
    const auto s = spell (midiPitch, key);
    // The octave belongs to the letter: B#3 = 60, Cb4 = 59.
    const int natural = midiPitch - s.accidental;
    const int octave = floorDiv (natural, 12) - 1;
    return spellPitchClass (midiPitch, key) + std::to_string (octave);
}

std::string scaleDegree (int midiPitch, Key key)
{
    return degreeLabel (midiPitch, key, key.isMinor() ? naturalMinorSteps : majorSteps);
}

std::string degreeFromMajor (int midiPitch, Key key)
{
    return degreeLabel (midiPitch, key, majorSteps);
}

//==============================================================================
// Key detection

namespace
{
// C. L. Krumhansl and E. J. Kessler (1982), probe-tone key profiles.
constexpr std::array<double, 12> kkMajor { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
constexpr std::array<double, 12> kkMinor { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

double correlation (const std::array<double, 12>& hist, const std::array<double, 12>& profile, int tonic) noexcept
{
    double mx = 0.0, my = 0.0;
    for (int i = 0; i < 12; ++i)
    {
        mx += hist[static_cast<std::size_t> (mod (tonic + i, 12))];
        my += profile[static_cast<std::size_t> (i)];
    }
    mx /= 12.0;
    my /= 12.0;

    double sxy = 0.0, sxx = 0.0, syy = 0.0;
    for (int i = 0; i < 12; ++i)
    {
        const double dx = hist[static_cast<std::size_t> (mod (tonic + i, 12))] - mx;
        const double dy = profile[static_cast<std::size_t> (i)] - my;
        sxy += dx * dy;
        sxx += dx * dx;
        syy += dy * dy;
    }
    return (sxx > 0.0 && syy > 0.0) ? sxy / std::sqrt (sxx * syy) : 0.0;
}

bool inKeyFamily (int interval, bool minor) noexcept
{
    if (! minor)
        return std::find (majorSteps.begin(), majorSteps.end(), interval) != majorSteps.end();
    // Natural minor plus the raised 6th and 7th.
    return std::find (naturalMinorSteps.begin(), naturalMinorSteps.end(), interval) != naturalMinorSteps.end()
        || interval == 9 || interval == 11;
}

// Weights of the melodic cues; the profile correlation is in -1..1.
constexpr double firstNoteTonicBonus = 0.15;
constexpr double lastNoteTonicBonus  = 0.25;
constexpr double outsideScalePenalty = 0.60;  // times the share of time outside the scale
constexpr double rawLeadingTonePenalty = 0.05; // minor key, raised 7th and no tonic after it

} // namespace

namespace
{
/** Scores all 24 keys on a pitch-class weight profile. firstPc / lastPc are the
    first and last notes' pitch classes, or -1 when unknown (audio). */
std::optional<KeyEstimate> scoreKeys (const std::array<double, 12>& hist, int firstPc, int lastPc)
{
    double total = 0.0;
    for (auto v : hist)
        total += std::max (0.0, v);
    if (! (total > 0.0) || ! std::isfinite (total))
        return std::nullopt;

    struct Candidate { Key key; double score; };
    std::vector<Candidate> all;
    all.reserve (24);

    for (int tonic = 0; tonic < 12; ++tonic)
    {
        for (const bool minor : { false, true })
        {
            double score = correlation (hist, minor ? kkMinor : kkMajor, tonic);

            double outside = 0.0;
            for (int pc = 0; pc < 12; ++pc)
                if (! inKeyFamily (mod (pc - tonic, 12), minor))
                    outside += std::max (0.0, hist[static_cast<std::size_t> (pc)]);
            score -= outsideScalePenalty * outside / total;

            if (firstPc == tonic) score += firstNoteTonicBonus;
            if (lastPc == tonic)  score += lastNoteTonicBonus;

            // A raised 7th in "minor" that never resolves is weaker evidence.
            if (minor && hist[static_cast<std::size_t> (mod (tonic + 11, 12))] > 0.0
                      && hist[static_cast<std::size_t> (tonic)] <= 0.0)
                score -= rawLeadingTonePenalty;

            all.push_back ({ { tonic, minor ? Mode::naturalMinor : Mode::major }, score });
        }
    }

    std::sort (all.begin(), all.end(), [] (const Candidate& x, const Candidate& y)
    {
        if (x.score != y.score) return x.score > y.score;
        // Stable, explainable tie-break: fewer accidentals, then major.
        const int fa = std::abs (keySignatureFifths (x.key));
        const int fb = std::abs (keySignatureFifths (y.key));
        if (fa != fb) return fa < fb;
        return ! x.key.isMinor() && y.key.isMinor();
    });

    const double margin = all[0].score - all[1].score;
    return KeyEstimate { all[0].key, all[0].score, std::clamp (margin / 0.5, 0.0, 1.0) };
}
} // namespace

std::optional<KeyEstimate> detectKey (const std::vector<Note>& notes)
{
    std::array<double, 12> hist {};
    const Note* first = nullptr;
    const Note* last = nullptr;

    for (const auto& n : notes)
    {
        if (n.durationBeats <= 0.0 || n.pitch < 0 || n.pitch > 127)
            continue;
        hist[static_cast<std::size_t> (n.pitch % 12)] += n.durationBeats;
        if (first == nullptr || n.startBeat < first->startBeat) first = &n;
        if (last == nullptr || n.startBeat >= last->startBeat) last = &n;
    }

    if (first == nullptr)
        return std::nullopt;
    return scoreKeys (hist, first->pitch % 12, last->pitch % 12);
}

std::optional<KeyEstimate> detectKeyFromProfile (const std::array<double, 12>& weights, int firstPc, int lastPc)
{
    const auto valid = [] (int pc) { return pc >= 0 && pc < 12 ? pc : -1; };
    return scoreKeys (weights, valid (firstPc), valid (lastPc));
}

Key refineMinorForm (Key key, const std::vector<Note>& notes)
{
    if (! key.isMinor())
        return key;

    bool raised6 = false, raised7 = false;
    for (const auto& n : notes)
    {
        const int interval = mod (n.pitch - key.tonic, 12);
        raised6 = raised6 || interval == 9;
        raised7 = raised7 || interval == 11;
    }

    key.mode = raised7 ? (raised6 ? Mode::melodicMinor : Mode::harmonicMinor) : Mode::naturalMinor;
    return key;
}

//==============================================================================
// Validation

std::vector<ClipIssue> validateClip (const Clip& c)
{
    std::vector<ClipIssue> issues;
    const auto add = [&] (std::string field, std::string message)
    {
        issues.push_back ({ std::move (field), std::move (message) });
    };

    if (! isFiniteNumber (c.bpm) || c.bpm < 20.0 || c.bpm > 999.0)
        add ("bpm", "tempo must be a finite number from 20 to 999 BPM");

    const auto& ts = c.timeSignature;
    const bool denominatorOk = ts.denominator == 1 || ts.denominator == 2 || ts.denominator == 4
                            || ts.denominator == 8 || ts.denominator == 16 || ts.denominator == 32;
    if (ts.numerator < 1 || ts.numerator > 32 || ! denominatorOk)
        add ("timeSignature", "time signature must be 1..32 over 1, 2, 4, 8, 16 or 32");

    if (! isFiniteNumber (c.lengthBeats) || c.lengthBeats < 0.0)
        add ("lengthBeats", "clip length must be a finite number of beats, 0 or more");

    for (std::size_t i = 0; i < c.notes.size(); ++i)
    {
        const auto& n = c.notes[i];
        const std::string at = "notes[" + std::to_string (i) + "].";

        if (n.pitch < 0 || n.pitch > 127)
            add (at + "pitch", "pitch must be a MIDI note from 0 to 127, got " + std::to_string (n.pitch));
        if (! isFiniteNumber (n.startBeat) || n.startBeat < 0.0)
            add (at + "startBeat", "start must be a finite beat, 0 or later");
        if (! isFiniteNumber (n.durationBeats) || n.durationBeats <= 0.0)
            add (at + "durationBeats", "duration must be a finite number of beats above 0");
        if (n.velocity < 1 || n.velocity > 127)
            add (at + "velocity", "velocity must be from 1 to 127");

        if (c.lengthBeats > 0.0 && isFiniteNumber (n.startBeat) && isFiniteNumber (n.durationBeats)
            && n.startBeat + n.durationBeats > c.lengthBeats + 1e-9)
            add (at + "durationBeats", "note runs past the end of the clip");
    }

    return issues;
}

namespace
{
using nlohmann::json;

/** Reads an integer field that must be a whole JSON number in range. */
bool readInt (const json& obj, const char* name, const std::string& field, int lo, int hi,
              int& out, std::vector<ClipIssue>& issues)
{
    const auto& v = obj.at (name);
    if (! v.is_number())
    {
        issues.push_back ({ field, "must be a number" });
        return false;
    }
    const double d = v.get<double>();
    if (! std::isfinite (d) || d != std::floor (d))
    {
        issues.push_back ({ field, "must be a whole number, got " + v.dump() });
        return false;
    }
    if (d < lo || d > hi)
    {
        issues.push_back ({ field, "must be from " + std::to_string (lo) + " to " + std::to_string (hi)
                                   + ", got " + v.dump() });
        return false;
    }
    out = static_cast<int> (d);
    return true;
}

bool readDouble (const json& obj, const char* name, const std::string& field,
                 double& out, std::vector<ClipIssue>& issues)
{
    const auto& v = obj.at (name);
    if (! v.is_number())
    {
        issues.push_back ({ field, "must be a number" });
        return false;
    }
    out = v.get<double>();
    return true;
}

ParsedClip finish (Clip clip, std::vector<ClipIssue> issues)
{
    // Only check what the reader could hold; skip duplicates for fields that
    // already failed to read.
    for (auto& i : validateClip (clip))
    {
        const bool already = std::any_of (issues.begin(), issues.end(),
                                          [&] (const ClipIssue& e) { return e.field == i.field; });
        if (! already)
            issues.push_back (std::move (i));
    }

    ParsedClip result;
    result.issues = std::move (issues);
    if (result.issues.empty())
        result.clip = std::move (clip);
    return result;
}
} // namespace

ParsedClip parseClipJson (std::string_view text)
{
    const json doc = json::parse (text.begin(), text.end(), nullptr, false);
    if (doc.is_discarded() || ! doc.is_object())
        return { std::nullopt, { { "", "not a JSON object" } } };

    Clip clip;
    std::vector<ClipIssue> issues;

    if (! doc.contains ("bpm"))
        issues.push_back ({ "bpm", "missing" });
    else
        readDouble (doc, "bpm", "bpm", clip.bpm, issues);

    if (doc.contains ("timeSignature"))
    {
        const auto& ts = doc["timeSignature"];
        if (! ts.is_array() || ts.size() != 2)
        {
            issues.push_back ({ "timeSignature", "must be [numerator, denominator]" });
        }
        else
        {
            const json wrap { { "n", ts[0] }, { "d", ts[1] } };
            readInt (wrap, "n", "timeSignature", 1, 32, clip.timeSignature.numerator, issues);
            readInt (wrap, "d", "timeSignature", 1, 32, clip.timeSignature.denominator, issues);
        }
    }

    if (doc.contains ("lengthBeats"))
        readDouble (doc, "lengthBeats", "lengthBeats", clip.lengthBeats, issues);

    if (! doc.contains ("notes") || ! doc["notes"].is_array())
    {
        issues.push_back ({ "notes", "must be an array" });
        return finish (std::move (clip), std::move (issues));
    }

    const auto& notes = doc["notes"];
    for (std::size_t i = 0; i < notes.size(); ++i)
    {
        const std::string at = "notes[" + std::to_string (i) + "].";
        const auto& jn = notes[i];
        if (! jn.is_object())
        {
            issues.push_back ({ "notes[" + std::to_string (i) + "]", "must be an object" });
            continue;
        }

        Note n;
        for (const char* required : { "pitch", "startBeat", "durationBeats" })
            if (! jn.contains (required))
                issues.push_back ({ at + required, "missing" });

        if (jn.contains ("pitch"))
            readInt (jn, "pitch", at + "pitch", 0, 127, n.pitch, issues);
        if (jn.contains ("startBeat"))
            readDouble (jn, "startBeat", at + "startBeat", n.startBeat, issues);
        if (jn.contains ("durationBeats"))
            readDouble (jn, "durationBeats", at + "durationBeats", n.durationBeats, issues);
        if (jn.contains ("velocity"))
            readInt (jn, "velocity", at + "velocity", 1, 127, n.velocity, issues);

        clip.notes.push_back (n);
    }

    return finish (std::move (clip), std::move (issues));
}

//==============================================================================
// Compact text form

std::string toCompactString (const Clip& c)
{
    std::string s = "bpm=" + formatNumber (c.bpm)
                  + " ts=" + std::to_string (c.timeSignature.numerator) + "/" + std::to_string (c.timeSignature.denominator)
                  + " len=" + formatNumber (c.lengthBeats) + " |";

    for (const auto& n : c.notes)
        s += " " + std::to_string (n.pitch) + "@" + formatNumber (n.startBeat)
           + "+" + formatNumber (n.durationBeats) + "v" + std::to_string (n.velocity);
    return s;
}

namespace
{
bool parseNumber (std::string_view t, double& out)
{
    if (t.empty() || t.find_first_not_of ("0123456789.eE+-") != std::string_view::npos || t.front() == '+') return false;
    std::istringstream in { std::string (t) };
    in.imbue (std::locale::classic());
    return (in >> out) && in.peek() == std::istringstream::traits_type::eof();
}

bool parseInt (std::string_view t, int& out) noexcept
{
    if (t.empty()) return false;
    const auto r = std::from_chars (t.data(), t.data() + t.size(), out);
    return r.ec == std::errc() && r.ptr == t.data() + t.size();
}

std::vector<std::string_view> splitSpaces (std::string_view s)
{
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < s.size())
    {
        while (i < s.size() && s[i] == ' ') ++i;
        const std::size_t start = i;
        while (i < s.size() && s[i] != ' ') ++i;
        if (i > start) out.push_back (s.substr (start, i - start));
    }
    return out;
}
} // namespace

ParsedClip parseCompactClip (std::string_view text)
{
    const auto bar = text.find ('|');
    if (bar == std::string_view::npos)
        return { std::nullopt, { { "", "missing '|' between header and notes" } } };

    Clip clip;
    std::vector<ClipIssue> issues;

    bool sawBpm = false;
    for (const auto tok : splitSpaces (text.substr (0, bar)))
    {
        const auto eq = tok.find ('=');
        const auto name = tok.substr (0, eq);
        const auto value = eq == std::string_view::npos ? std::string_view {} : tok.substr (eq + 1);

        if (name == "bpm")
        {
            sawBpm = parseNumber (value, clip.bpm);
            if (! sawBpm) issues.push_back ({ "bpm", "not a number" });
        }
        else if (name == "len")
        {
            if (! parseNumber (value, clip.lengthBeats)) issues.push_back ({ "lengthBeats", "not a number" });
        }
        else if (name == "ts")
        {
            const auto slash = value.find ('/');
            if (slash == std::string_view::npos
                || ! parseInt (value.substr (0, slash), clip.timeSignature.numerator)
                || ! parseInt (value.substr (slash + 1), clip.timeSignature.denominator))
                issues.push_back ({ "timeSignature", "must look like 4/4" });
        }
        else
        {
            issues.push_back ({ std::string (name), "unknown header field" });
        }
    }
    if (! sawBpm && std::none_of (issues.begin(), issues.end(), [] (const ClipIssue& i) { return i.field == "bpm"; }))
        issues.push_back ({ "bpm", "missing" });

    const auto tokens = splitSpaces (text.substr (bar + 1));
    for (std::size_t i = 0; i < tokens.size(); ++i)
    {
        const auto tok = tokens[i];
        const std::string at = "notes[" + std::to_string (i) + "]";
        const auto atPos = tok.find ('@');
        const auto plus = tok.find ('+', atPos == std::string_view::npos ? 0 : atPos);
        const auto vel = tok.find ('v', plus == std::string_view::npos ? 0 : plus);

        Note n;
        if (atPos == std::string_view::npos || plus == std::string_view::npos || vel == std::string_view::npos
            || ! parseInt (tok.substr (0, atPos), n.pitch)
            || ! parseNumber (tok.substr (atPos + 1, plus - atPos - 1), n.startBeat)
            || ! parseNumber (tok.substr (plus + 1, vel - plus - 1), n.durationBeats)
            || ! parseInt (tok.substr (vel + 1), n.velocity))
        {
            issues.push_back ({ at, "must look like pitch@start+durationVvelocity, e.g. 60@0+1v100" });
            continue;
        }
        clip.notes.push_back (n);
    }

    return finish (std::move (clip), std::move (issues));
}

} // namespace aurora::theory
