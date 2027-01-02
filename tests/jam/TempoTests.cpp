// SPDX-License-Identifier: AGPL-3.0-only
// Nobody has played into it yet: the strokes here are made by a formula, with a human's small errors.
#include "aurora/jam/LightInstrument.h"
#include "aurora/jam/TempoEar.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <numbers>
#include <vector>

using namespace aurora::jam;

namespace
{
constexpr double rate = 48000.0;

struct Played { std::vector<double> beats, strokes; };

/** Eighth notes, and every fourth beat a single quarter, at a tempo that may change. */
Played play (const std::function<double (double)>& bpmAt, double seconds, double error = 0.012, double quietFrom = 1.0e9, double quietTo = 1.0e9)
{
    Played p;
    std::uint32_t r = 7;
    const auto human = [&] { r = r * 1664525u + 1013904223u; return error * ((double) (r >> 8) / 8388608.0 - 1.0); };
    int n = 0;
    for (double t = 0.5; t < seconds; ++n)
    {
        const auto beat = 60.0 / bpmAt (t);
        p.beats.push_back (t);
        if (t < quietFrom || t >= quietTo)
        {
            p.strokes.push_back (t + human());
            if (n % 4 != 3)
                p.strokes.push_back (t + 0.5 * beat + human());
        }
        t += beat;
    }
    return p;
}

std::vector<float> strings (const std::vector<double>& strokes, double seconds, bool chords)
{
    std::vector<float> out ((std::size_t) (seconds * rate), 0.0f);
    std::uint32_t r = 5;
    for (std::size_t i = 0; i < strokes.size(); ++i)
    {
        const auto length = i + 1 < strokes.size() ? std::min (0.8, strokes[i + 1] - strokes[i]) : 0.5;
        const std::vector<int> notes = chords ? std::vector<int> { 52, 56, 59 } : std::vector<int> { 52 + (int) (i * 5 % 12) };
        for (const auto note : notes)
        {
            const auto hz = 440.0 * std::pow (2.0, (note - 69) / 12.0);
            for (std::size_t k = 0, at = (std::size_t) (strokes[i] * rate); k < (std::size_t) (length * rate) && at + k < out.size(); ++k)
            {
                const auto t = (double) k / rate, turn = 2.0 * std::numbers::pi * hz * t;
                r = r * 1664525u + 1013904223u;
                out[at + k] += (float) (0.15 * std::exp (-1.3 * t) * std::min ({ 1.0, t / 0.002, (length - t) / 0.02 }) * (std::sin (turn) + 0.5 * std::sin (2.0 * turn + 1.0) + 0.3 * std::sin (3.0 * turn + 2.0)))
                             + (k < 280 ? 0.05f * ((float) (r >> 8) / 8388608.0f - 1.0f) : 0.0f);
            }
        }
    }
    return out;
}

struct Band { double began = -1.0, bpm = 0.0, off = 0.0; int beats = 0; std::vector<TapeEvent> events; };

/** What the players do to it. off: how far from your beat theirs are, at worst, from `from` on. */
Band listen (LightInstrument& light, const std::vector<float>& sound, const std::vector<double>& beats, double from, std::size_t block = 480)
{
    Band b;
    std::vector<float> out (block);
    for (std::size_t i = 0; i + block <= sound.size(); i += block)
    {
        std::fill (out.begin(), out.end(), 0.0f);
        light.hearInput (sound.data() + i, block);
        light.render (out.data(), block);
        while (const auto e = light.getTapeFeed().pop())
        {
            b.events.push_back (*e);
            if (e->kind != TapeEvent::Kind::sound || e->step % 4 != 0)
                continue;
            if (b.began < 0.0)
                b.began = e->time;
            if (e->time < from || e->time > beats.back())
                continue;
            auto nearest = 1.0e9;
            for (const auto t : beats)
                nearest = std::min (nearest, std::abs (t - e->time));
            b.off = std::max (b.off, nearest);
            ++b.beats;
        }
    }
    b.bpm = light.getShown().bpm;
    return b;
}

std::unique_ptr<LightInstrument> studio (double bpm, bool follows = true)
{
    auto light = std::make_unique<LightInstrument>();
    light->prepare (rate);
    light->setBpm (bpm);
    light->setOpen (true);
    light->setGuitarEar (true);
    light->setTempoFromYou (follows);
    return light;
}
} // namespace

TEST_CASE ("Tempo: they listen first, and come in on your beat, at your tempo", "[jam][tempo]")
{
    for (const auto bpm : { 75.0, 92.0, 104.0, 120.0 })
        for (const bool chords : { false, true })
        {
            INFO (bpm << (chords ? " chords" : " notes"));
            const auto you = play ([=] (double) { return bpm; }, 16.0);
            auto light = studio (92.0);
            const auto band = listen (*light, strings (you.strokes, 16.0, chords), you.beats, 6.0);
            CHECK (band.began > 1.0);
            CHECK (band.began < 4.0);
            CHECK (std::abs (band.bpm / bpm - 1.0) < 0.02);
            CHECK (band.beats > 10);
            CHECK (band.off < 0.06);
            CHECK (light->getBpm() == 92.0);        // what was asked for is not overwritten
        }
}

TEST_CASE ("Tempo: they follow when you get faster, slower, jump or stop for a moment", "[jam][tempo]")
{
    const auto faster = [] (double t) { return t < 8.0 ? 90.0 : std::min (110.0, 90.0 + (t - 8.0) * 1.5); };
    const auto slower = [] (double t) { return t < 8.0 ? 110.0 : std::max (85.0, 110.0 - (t - 8.0) * 1.5); };
    const auto jump = [] (double t) { return t < 12.0 ? 90.0 : 115.0; };
    for (const auto& [bpmAt, asked] : { std::pair<std::function<double (double)>, double> { faster, 90.0 }, { slower, 110.0 } })
    {
        const auto you = play (bpmAt, 28.0);
        auto light = studio (asked);
        const auto band = listen (*light, strings (you.strokes, 28.0, false), you.beats, 6.0);
        CHECK (band.off < 0.12);                    // also on the way
        CHECK (std::abs (band.bpm / bpmAt (27.0) - 1.0) < 0.03);
    }
    {
        const auto you = play (jump, 26.0);
        auto light = studio (90.0);
        const auto band = listen (*light, strings (you.strokes, 26.0, false), you.beats, 21.0);               // a few bars to make sure
        CHECK (band.off < 0.06);
        CHECK (std::abs (band.bpm / 115.0 - 1.0) < 0.02);
    }
    {
        // You stop for five beats and come back in on a beat that is not theirs.
        auto you = play ([] (double) { return 104.0; }, 26.0, 0.012, 11.0, 13.8);
        for (auto& t : you.strokes)
            if (t > 12.5) t += 0.13;
        for (auto& t : you.beats)
            if (t > 12.5) t += 0.13;
        auto light = studio (92.0);
        const auto band = listen (*light, strings (you.strokes, 26.0, false), you.beats, 19.0);
        CHECK (band.off < 0.06);
        CHECK (std::abs (band.bpm / 104.0 - 1.0) < 0.02);
    }
}

TEST_CASE ("Tempo: who plays nothing but off the beat is left in peace; who began there is understood", "[jam][tempo]")
{
    TempoEar ear;
    TempoEar::Beat theirs { 100.0, 0.0 };
    for (int i = 0; i < 60; ++i)
    {
        ear.strike (0.3 + 0.6 * i);
        theirs = ear.lead (theirs, false);
    }
    CHECK (theirs.bpm == Catch::Approx (100.0).epsilon (0.002));
    CHECK (std::abs (std::remainder (theirs.at, 0.6)) < 0.03);

    ear.reset();
    theirs = { 100.0, 0.3 };                        // they are half a beat wrong, and you play on the beat and a little between
    for (int i = 0; i < 40; ++i)
    {
        ear.strike (0.6 * i);
        theirs = ear.lead (theirs, false);
        if (i % 4 == 1)
            ear.strike (0.6 * i + 0.3), theirs = ear.lead (theirs, false);
    }
    CHECK (std::abs (std::remainder (theirs.at, 0.6)) < 0.03);
}

TEST_CASE ("Tempo: a swinging style, nonsense, and no beat at all", "[jam][tempo]")
{
    TempoEar ear;
    for (int i = 0; i < 6; ++i)
    {
        ear.strike (0.5 * i);
        ear.strike (0.5 * i + 0.5 * 2.0 / 3.0);
    }
    const auto b = ear.find (110.0, true);
    REQUIRE (b);
    CHECK (b->bpm == Catch::Approx (120.0).epsilon (0.02));
    CHECK (std::abs (std::remainder (b->at, 0.5)) < 0.03);

    ear.reset();
    CHECK_FALSE (ear.find (100.0, false, true));
    ear.strike (std::nan (""));
    CHECK (ear.getCount() == 0);
    for (const auto t : { 0.0, 0.01, 0.02 })        // one stroke over three strings
        ear.strike (t);
    CHECK (ear.getCount() == 1);
    for (const auto t : { 0.31, 0.47, 1.02, 1.19, 1.63, 2.35, 2.48 })
        ear.strike (t);
    if (const auto some = ear.find (100.0, false, true))    // pressed for an answer it says one that can be played
    {
        CHECK (some->bpm >= 50.0);
        CHECK (some->bpm <= 200.0);
        CHECK (std::isfinite (some->at));
    }
    const auto same = ear.lead ({ 0.0, 0.0 }, false);
    CHECK (same.bpm == 0.0);
}

TEST_CASE ("Tempo: a few notes, switched off, by hand or with a project: the tempo is the one that was asked for", "[jam][tempo]")
{
    const auto you = play ([] (double) { return 120.0; }, 14.0);
    const auto sound = strings (you.strokes, 14.0, false);
    {
        auto light = studio (92.0);
        const auto band = listen (*light, strings ({ 0.5, 0.9, 1.3 }, 6.0, false), you.beats, 100.0);
        CHECK (band.began > 2.0);                   // you have finished, and they answer
        CHECK (band.began < 3.5);
        CHECK (band.bpm == 92.0);
        CHECK (std::any_of (band.events.begin(), band.events.end(), [] (const TapeEvent& e) { return e.sound.kind == Sound::Kind::soloGuitar; }));
    }
    {
        auto light = studio (92.0, false);
        const auto band = listen (*light, sound, you.beats, 100.0);
        CHECK (band.began < 1.0);                   // as before: with your first note
        CHECK (band.bpm == 92.0);
    }
    {
        auto light = studio (92.0);
        (void) listen (*light, sound, you.beats, 100.0);
        CHECK (std::abs (light->getShown().bpm / 120.0 - 1.0) < 0.02);
        light->setBpm (80.0);                       // somebody turns the knob
        (void) listen (*light, std::vector<float> (4800, 0.0f), you.beats, 100.0);
        CHECK (light->getShown().bpm == 80.0);
    }
    {
        auto light = studio (92.0);
        light->follow (0.0, {});
        light->startBand();
        const auto band = listen (*light, sound, you.beats, 100.0);
        CHECK (band.bpm == 92.0);
    }
}

TEST_CASE ("Tempo: on the tape what was on a beat stays on it, though they got faster", "[jam][tempo]")
{
    const auto you = play ([] (double t) { return t < 8.0 ? 90.0 : std::min (115.0, 90.0 + (t - 8.0) * 2.0); }, 26.0, 0.0);
    auto light = studio (90.0);
    const auto band = listen (*light, strings (you.strokes, 26.0, false), you.beats, 6.0);
    TapeFeed feed;
    JamTape tape;
    for (const auto& e : band.events)
    {
        feed.push (e);
        tape.collect (feed);
    }
    const auto take = tape.getJustPlayed (26.0);
    REQUIRE (take.bpm > 0.0);
    int drums = 0;
    for (const auto& part : take.parts)
        if (part.who == TakePart::Who::player && part.index == (int) Player::drums)
            for (const auto& n : part.notes)
            {
                const auto sixteenths = n.start * take.bpm / 15.0;
                CHECK (std::abs (sixteenths - std::round (sixteenths)) < 0.02);
                ++drums;
            }
    CHECK (drums > 50);
}

TEST_CASE ("Tempo: players that were stopped are let in again, and listen before they begin", "[jam][tempo][studio]")
{
    const auto you = play ([] (double) { return 110.0; }, 16.0);
    const auto sound = strings (you.strokes, 16.0, false);
    {
        auto light = studio (92.0);
        light->stopBand();                          // as the studio does when it opens
        const auto band = listen (*light, sound, you.beats, 100.0);
        CHECK_FALSE (light->getShown().playing);
    }
    {
        auto light = studio (92.0);
        light->stopBand();
        light->letBandJoin();                       // the guitar's button
        const auto band = listen (*light, sound, you.beats, 6.0);
        CHECK (band.began > 1.0);
        CHECK (std::abs (band.bpm / 110.0 - 1.0) < 0.02);
    }
}
