// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/LightInstrument.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <vector>

using namespace aurora::jam;

namespace
{
/** Players with a clock: steps come when they are due. */
struct Session
{
    Players band;
    double now = 0.0, nextStep = 0.0;
    std::vector<Players::Exchange> talk;

    Session() { band.start(); }
    void run (double seconds, int note = -1)
    {
        const auto end = now + seconds;
        for (; now < end; now += 0.005)
        {
            if (note >= 0)
                band.hear (note, 0.7f, now);
            if (band.isRunning() && now >= nextStep)
            {
                band.step (now);
                nextStep += band.sixteenth();
            }
            if (const auto e = band.getLastExchange(); talk.empty() ? e.count > 0 : e.count != talk.back().count)
                talk.push_back (e);
        }
    }
};

float rms (const std::vector<float>& v, std::size_t from = 0)
{
    double sum = 0.0;
    for (auto i = from; i < v.size(); ++i)
        sum += (double) v[i] * v[i];
    return (float) std::sqrt (sum / (double) (v.size() - from));
}

/** How much of one frequency there is (Goertzel). */
double strengthAt (const std::vector<float>& v, double hz, double rate)
{
    const auto w = 2.0 * std::numbers::pi * hz / rate, c = 2.0 * std::cos (w);
    double a = 0.0, b = 0.0;
    for (const auto x : v)
    {
        const auto n = x + c * a - b;
        b = a;
        a = n;
    }
    return std::sqrt (std::max (0.0, a * a + b * b - c * a * b)) / (double) v.size();
}
}

TEST_CASE ("Jam: keys, chords and steps", "[jam]")
{
    const Key c, eFlatMinor { 3, true };
    CHECK (c.chord (1) == std::array { 48, 52, 55 });
    CHECK (c.chord (6) == std::array { 57, 60, 52 });
    CHECK (c.contains (71));
    CHECK_FALSE (c.contains (70));
    for (int note = 0; note < 128; ++note)
        for (const auto k : { c, eFlatMinor })
            if (k.contains (note))
                CHECK (k.noteAt (k.stepOf (note)) == note);
    CHECK (c.nearest (60.4f) == 60);
    CHECK (eFlatMinor.contains (eFlatMinor.nearest (64.0f)));
    for (int d = 1; d <= 7; ++d)
        CHECK ((eFlatMinor.root (d) >= 31 && eFlatMinor.root (d) <= 43));
}

TEST_CASE ("Jam: when you pause somebody takes your phrase, then another answers him", "[jam]")
{
    Session s;
    for (const auto n : { 60, 64, 67, 72 })
        s.run (0.4, n);
    CHECK (s.band.getSpeaker() == nobody);   // nobody talks while you do
    s.run (1.2);
    REQUIRE (s.talk.size() == 1);
    CHECK (s.talk[0].from == you);
    CHECK (s.talk[0].to == (int) Player::piano);
    CHECK (s.band.getLastPhrase().count >= 4);

    s.run (9.0);
    REQUIRE (s.talk.size() >= 3);
    CHECK (s.talk[1].from == s.talk[0].to);
    CHECK (s.talk[1].to != s.talk[1].from);
    CHECK (s.talk[2].from == s.talk[1].to);
}

TEST_CASE ("Jam: they make way at once when you play", "[jam]")
{
    Session s;
    s.run (0.5, 60);
    s.run (0.5, 64);
    for (int i = 0; i < 400 && s.band.getSpeaker() == nobody; ++i)
        s.run (0.01);
    REQUIRE (s.band.getSpeaker() != nobody);
    s.run (0.006, 67);
    CHECK (s.band.getSpeaker() == nobody);
    s.run (2.0, 67);
    CHECK (s.band.getSpeaker() == nobody);
}

TEST_CASE ("Jam: together, a second player joins in and nobody stops when you play", "[jam]")
{
    int bothAt = 0, longest = 0, wrong = 0, whileYouPlay = 0;
    for (const bool together : { false, true })
    {
        Session s;
        s.band.setManner (together ? Manner::together : Manner::turns);
        for (const auto n : { 60, 64, 67, 72 })
            s.run (0.4, n);
        int both = 0, alone = 0;
        for (int i = 0; i < 1200; ++i)
        {
            s.run (0.01);
            const auto one = s.band.getSpeaker(), two = s.band.getSecond();
            both += one != nobody && two != nobody ? 1 : 0;
            alone += one == nobody ? 1 : 0;
            wrong += one != nobody && one == two ? 1 : 0;
            longest = std::max (longest, (int) s.band.getLastPhrase().count);
        }
        if (! together)
        {
            CHECK (both == 0);
            continue;
        }
        bothAt = both;
        CHECK (alone < 600);          // they play most of the time
        for (int i = 0; i < 600 && s.band.getSpeaker() == nobody; ++i)
            s.run (0.01);
        REQUIRE (s.band.getSpeaker() != nobody);
        s.run (0.006, 67);
        CHECK (s.band.getSpeaker() != nobody);
        for (int i = 0; i < 12; ++i)
        {
            s.run (0.65, std::array { 60, 64, 67, 72 }[(std::size_t) (i % 4)]);
            whileYouPlay += s.band.getSpeaker() != nobody ? 1 : 0;
        }
        CHECK (s.band.isRunning());
    }
    CHECK (bothAt > 200);             // more than two of the twelve seconds
    CHECK (longest >= 8);
    CHECK (wrong == 0);
    CHECK (whileYouPlay >= 6);
}

TEST_CASE ("Jam: mixed, they do not keep to one way of playing", "[jam]")
{
    int ways[3] {};      // turns, together, one alone
    int changes = 0, last = -1;
    std::vector<int> speakers (4);
    Session s;
    s.band.setManner (Manner::mixed);
    for (int round = 0; round < 10; ++round)
    {
        for (const auto n : { 60, 64, 67, 72 })
            s.run (0.4, n);
        for (int i = 0; i < 80; ++i)
        {
            s.run (0.1);
            const auto way = s.band.isTogether() ? 1 : s.band.getSoloist() != nobody ? 2 : 0;
            ++ways[way];
            changes += last >= 0 && way != last ? 1 : 0;
            last = way;
            if (const auto who = s.band.getSpeaker(); who >= 0)
                ++speakers[(std::size_t) who];
        }
    }
    for (const auto w : ways)
        CHECK (w > 80);          // each at least a tenth of the time
    CHECK (changes >= 8);
    for (const auto p : { Player::bass, Player::piano, Player::strings })
        CHECK (speakers[(std::size_t) p] > 40);
}

TEST_CASE ("Jam: together, everything stays in the key and nobody plays who rests", "[jam]")
{
    for (int without = 0; without < 4; ++without)
    {
        Players band ((std::uint32_t) (without + 3));
        band.setManner (without % 2 == 0 ? Manner::together : Manner::mixed);
        const Key key { 9, true };
        band.setKey (key);
        band.setPresent ((Player) without, false);
        band.start();
        for (int step = 0; step < 16 * 40; ++step)
        {
            const auto now = step * band.sixteenth();
            if (step % 64 < 20)
                for (int k = 0; k < 8; ++k)
                    band.hear (key.noteAt (35 + (step / 4) % 5), 0.7f, now + k * 0.02);
            const auto list = band.step (now + 0.16);
            CHECK (list.view().size() < SoundList::capacity);
            for (const auto& s : list.view())
            {
                if (s.kind >= Sound::Kind::soloBass)
                    CHECK (key.contains (s.pitch));
                const auto who = s.kind == Sound::Kind::soloBass ? Player::bass : s.kind == Sound::Kind::soloPiano ? Player::piano
                               : s.kind == Sound::Kind::soloStrings ? Player::strings : Player::drums;
                if (s.kind >= Sound::Kind::soloBass)
                    CHECK ((int) who != without);
            }
        }
        for (int step = 0; step < 16 * 40 && band.isRunning(); ++step)
            (void) band.step (200.0 + step * band.sixteenth());
        CHECK_FALSE (band.isRunning());   // still rests when nobody plays
    }
}

TEST_CASE ("Jam: they play the chords they are given, round and round", "[jam]")
{
    Players band;
    Song song;
    REQUIRE (readChords ("2 5 1 4", {}, song).empty());
    band.setSong (song);
    band.start();
    std::vector<int> bars;
    for (int step = 0; step < 16 * 6; ++step)
    {
        band.hear (61, 0.5f, step * 0.16);        // what you play does not lead them away
        (void) band.step (step * 0.16);
        if (step % 16 == 0)
            bars.push_back (band.getDegree());
    }
    CHECK (bars == std::vector<int> { 2, 5, 1, 4, 2, 5 });
}

TEST_CASE ("Jam: the mood sets how hard they play", "[jam]")
{
    Players soft, hard;
    soft.setMood (0.1f);
    hard.setMood (1.0f);
    soft.start();
    hard.start();
    for (int step = 0; step < 200; ++step)
    {
        (void) soft.step (step * 0.16);
        (void) hard.step (step * 0.16);
    }
    CHECK (soft.getEnergy() < 0.2f);
    CHECK (hard.getEnergy() > 0.9f);
}

TEST_CASE ("Jam: a player who rests is never asked", "[jam]")
{
    Session s;
    s.band.setPresent (Player::piano, false);
    s.band.setPresent (Player::strings, false);
    s.run (0.5, 60);
    s.run (12.0);
    REQUIRE_FALSE (s.talk.empty());
    CHECK (s.talk[0].to == (int) Player::bass);
    for (const auto& e : s.talk)
        CHECK ((e.to == (int) Player::bass || e.to == you));

    s.band.setPresent (Player::bass, false);
    s.run (0.5, 60);
    s.run (5.0);
    CHECK (s.band.getSpeaker() == nobody);
}

TEST_CASE ("Jam: answers stay in the key, in range and end at home", "[jam]")
{
    Players band (7);
    for (const auto key : { Key { 0, false }, Key { 3, true }, Key { 11, false }, Key { 6, true } })
    {
        band.setKey (key);
        Phrase mine;
        mine.add ({ key.noteAt (35), 0, 4 });
        mine.add ({ key.noteAt (37), 4, 2 });
        mine.add ({ key.noteAt (40), 6, 6 });
        for (int i = 0; i < 300; ++i)
        {
            const auto who = std::array { Player::bass, Player::piano, Player::strings }[(std::size_t) (i % 3)];
            const auto theirs = band.reply (mine, who);
            REQUIRE (theirs.count >= mine.count);
            for (const auto& n : theirs.view())
            {
                CHECK (key.contains (n.pitch));
                CHECK (n.pitch >= (who == Player::bass ? 31 : 59));
                CHECK (n.pitch <= (who == Player::bass ? 60 : 96));
                CHECK (n.length > 0);
            }
            const auto end = theirs.notes[theirs.count - 1].pitch;
            const auto home = key.chord (band.getDegree());
            CHECK (std::any_of (home.begin(), home.end(), [end] (int h) { return (end - h) % 12 == 0; }));
        }
    }
    CHECK (band.reply ({}, Player::piano).empty());
}

TEST_CASE ("Jam: they choose the chord that fits what you play", "[jam]")
{
    Session s;
    for (int bar = 0; bar < 3; ++bar)
        for (const auto n : { 65, 69, 72, 69 })   // F A C A, over and over
            s.run (0.65, n);
    CHECK ((s.band.getDegree() == 4 || s.band.getDegree() == 2 || s.band.getDegree() == 6));
    const auto chord = Key {}.chord (s.band.getDegree());
    CHECK (std::count_if (chord.begin(), chord.end(), [] (int n) { return n % 12 == 5 || n % 12 == 9 || n % 12 == 0; }) >= 2);
}

TEST_CASE ("Jam: nobody listening, they stop; bad input is ignored", "[jam]")
{
    Session s;
    s.run (0.5, 60);
    s.run (70.0);
    CHECK_FALSE (s.band.isRunning());

    Players band;
    band.hear (-5, 1.0f, 0.0);
    band.hear (60, 1.0f, std::nan (""));
    band.setBpm (std::nan (""));
    CHECK (band.getBpm() == 92.0);
    CHECK (band.step (0.0).view().empty());   // not started
}

TEST_CASE ("Jam: a slow hand finds the notes, a quick one slides", "[jam]")
{
    PitchGuide slow;
    double t = 0.0;
    for (float h = 0.0f; h <= 1.0f; h += 0.002f)
    {
        const auto r = slow.update (h, t += 1.0 / 60.0, {}, VoiceKind::human);
        CHECK (Key {}.contains (r.note));
        CHECK (r.pitch == Catch::Approx ((float) r.note).margin (0.05));
    }
    PitchGuide quick;
    float between = 0.0f;
    for (float h = 0.0f; h <= 1.0f; h += 0.05f)
    {
        const auto r = quick.update (h, t += 1.0 / 60.0, {}, VoiceKind::human);
        between = std::max (between, std::abs (r.pitch - (float) r.note));
    }
    CHECK (between > 0.3f);

    PitchGuide still;   // trembling half way between two notes
    int changes = 0, last = still.update (0.5f, 0.0, {}, VoiceKind::human).note;
    for (int i = 1; i < 200; ++i)
    {
        const auto n = still.update (0.4583f + (i % 2 == 0 ? 0.004f : -0.004f), i / 60.0, {}, VoiceKind::human).note;
        changes += n != last;
        last = n;
    }
    CHECK (changes <= 1);
}

TEST_CASE ("Jam: the instrument sings the note it is told, without clicks, at any block size", "[jam]")
{
    for (const auto kind : { VoiceKind::human, VoiceKind::violin, VoiceKind::bass })
        for (const auto rate : { 44100.0, 48000.0, 96000.0 })
        {
            auto instrument = std::make_unique<LightInstrument>();
            instrument->prepare (rate);
            instrument->setVoice (kind);
            for (std::size_t i = 0; i < numPlayers; ++i)
                instrument->setPlayer ((Player) i, false);
            instrument->setOpen (true);
            const auto note = lowestNoteOf (kind) + 9;
            std::vector<float> out ((std::size_t) rate, 0.0f);
            instrument->render (out.data(), 4096);
            CHECK (rms (std::vector<float> (out.begin(), out.begin() + 4096)) == 0.0f);

            instrument->sing (0, { (float) note, note }, 0.6f, 0.8f);
            for (std::size_t at = 4096, n = 0; at < out.size(); at += n)
            {
                n = std::min (out.size() - at, (std::size_t) (at % 700) + 1);
                instrument->render (out.data() + at, n);
            }
            CHECK (rms (out, out.size() / 2) > 0.03f);
            CHECK (*std::max_element (out.begin(), out.end()) <= 1.0f);

            const auto hz = 440.0 * std::exp2 ((note - 69) / 12.0);
            const std::vector<float> early (out.begin() + (std::ptrdiff_t) (rate * 0.2), out.begin() + (std::ptrdiff_t) (rate * 0.4));
            CHECK (strengthAt (early, hz, rate) > 4.0 * strengthAt (early, hz * 1.12, rate));

            instrument->sing (0, { (float) note, note }, 0.6f, 0.0f);
            std::vector<float> after ((std::size_t) rate * 5, 0.0f);
            instrument->render (after.data(), after.size());
            CHECK (rms (after, after.size() - 4800) < 1.0e-4f);
        }
}

TEST_CASE ("Jam: the players begin with you, stop when told and are silent when closed", "[jam]")
{
    auto instrument = std::make_unique<LightInstrument>();
    instrument->prepare (48000.0);
    std::vector<float> out (48000, 0.0f);
    const auto render = [&] (double seconds)
    {
        out.assign ((std::size_t) (seconds * 48000.0), 0.0f);
        for (std::size_t at = 0; at < out.size(); at += 480)
            instrument->render (out.data() + at, 480);
        return rms (out);
    };

    CHECK (render (0.5) == 0.0f);            // closed
    instrument->setOpen (true);
    render (0.5);
    CHECK_FALSE (instrument->getShown().playing);
    instrument->sing (0, { 60.0f, 60 }, 0.5f, 0.7f);
    render (0.4);
    CHECK (instrument->getShown().playing);
    instrument->sing (0, { 64.0f, 64 }, 0.5f, 0.7f);
    render (0.4);
    instrument->sing (0, { 64.0f, 64 }, 0.5f, 0.0f);
    CHECK (render (2.0) > 0.01f);
    CHECK (instrument->getShown().exchange.count >= 1);
    CHECK (instrument->getShown().exchange.from == you);
    CHECK (instrument->getShown().step > 8);

    instrument->stopBand();
    render (3.0);
    CHECK (render (0.5) < 1.0e-3f);
    instrument->sing (0, { 60.0f, 60 }, 0.5f, 0.7f);
    render (0.3);
    CHECK_FALSE (instrument->getShown().playing);   // told to stop: they wait until they are asked
    instrument->startBand();
    render (0.3);
    CHECK (instrument->getShown().playing);

    instrument->setOpen (false);
    render (0.2);
    CHECK (render (0.5) == 0.0f);
    CHECK_FALSE (instrument->getShown().playing);

    instrument->setOpen (true);
    const auto bad = std::nanf ("");
    instrument->sing (0, { bad, 60 }, bad, 0.7f);
    render (0.5);
    CHECK (std::all_of (out.begin(), out.end(), [] (float v) { return std::isfinite (v); }));
}

//==============================================================================
TEST_CASE ("Guest: your phrase goes out, his answer sounds, the others make way", "[jam][guest]")
{
    Session s;
    s.run (0.4, 67); s.run (0.4, 69); s.run (0.4, 71);
    s.run (0.9);
    REQUIRE (s.band.getYours().count == 1);
    CHECK (s.band.getYours().phrase.count == 3);
    CHECK (s.band.getYours().phrase.notes[0].pitch == 67);
    CHECK (std::abs (s.band.getYours().endStep * s.band.sixteenth() - 1.2) < 0.25);   // when you stopped, not when they noticed

    Phrase his;
    his.add ({ 72, 0, 4 });
    his.add ({ 76, 4, 4 });
    s.band.hearGuest (his);
    for (int i = 0; i < 100 && ! s.band.isGuestSpeaking(); ++i)
        s.run (0.05);
    REQUIRE (s.band.isGuestSpeaking());
    CHECK (s.band.getLastPhrase().notes[0].pitch == 72);   // as he played it
    s.run (0.1, 67);
    CHECK_FALSE (s.band.isGuestSpeaking());                 // you play: he makes way too
}

TEST_CASE ("Guest: he waits while you play, and an old answer is forgotten", "[jam][guest]")
{
    Phrase his;
    his.add ({ 72, 0, 4 });
    Session s;
    s.run (0.5, 67);
    s.band.hearGuest (his);
    s.run (2.0, 69);
    CHECK_FALSE (s.band.isGuestSpeaking());
    s.run (20.0, 69);
    bool spoke = false;
    for (int i = 0; i < 200; ++i)
    {
        s.run (0.05);
        spoke = spoke || s.band.isGuestSpeaking();
    }
    CHECK_FALSE (spoke);
    s.band.stop();
    s.band.hearGuest (his);
    s.band.start();
    s.run (3.0);
    CHECK_FALSE (s.band.isGuestSpeaking());
}

TEST_CASE ("Guest: nobody hears or sounds without an invitation", "[jam][guest]")
{
    auto light = std::make_unique<LightInstrument>();
    light->prepare (48000.0);
    light->setOpen (true);
    std::vector<float> block (480);
    const auto play = [&] (double seconds, int note)
    {
        for (int i = 0; i < (int) (seconds * 100.0); ++i)
        {
            light->sing (0, { (float) note, note }, 0.5f, note > 0 ? 0.6f : 0.0f);
            light->render (block.data(), block.size());
        }
    };
    Phrase his;
    his.add ({ 72, 0, 4 });

    play (0.5, 67); play (0.5, 69); play (1.5, 0);
    CHECK_FALSE (light->getGuest().takeYours().has_value());
    CHECK_FALSE (light->getGuest().answer (his));

    light->getGuest().setInvited (true);
    play (0.5, 67); play (0.5, 69); play (1.5, 0);
    const auto yours = light->getGuest().takeYours();
    REQUIRE (yours.has_value());
    CHECK (yours->phrase.count == 2);
    CHECK (yours->bpm == Catch::Approx (92.0));
    REQUIRE (light->getGuest().answer (his));
    bool heard = false;
    for (int i = 0; i < 60; ++i)
    {
        play (0.05, 0);
        heard = heard || light->getShown().guest;
    }
    CHECK (heard);

    REQUIRE (light->getGuest().answer (his));
    light->getGuest().setInvited (false);
    play (3.0, 0);
    CHECK_FALSE (light->getShown().guest);
}

TEST_CASE ("Guest: phrases as text, there and back, and nonsense is refused", "[jam][guest]")
{
    std::string error;
    const auto p = phraseFromText ("60:0:1 64:1.25:0.5", error);
    REQUIRE (p.count == 2);
    CHECK (p.notes[1].at == 5);
    CHECK (phraseToText (p) == "60:0:1 64:1.25:0.5");
    std::string many;
    for (int i = 0; i < 25; ++i)
        many += "60:0:1 ";
    for (const auto& bad : std::vector<std::string> { "", "  ", "60", "60:0", "60:0:1:90", "60:0:0", "60:-1:1", "128:0:1", "-1:0:1", "60.5:0:1", "60:15.5:1", "60:nan:1", "a:b:c", "60:0:1e400", many })
    {
        error.clear();
        INFO (bad);
        CHECK (phraseFromText (bad, error).empty());
        CHECK_FALSE (error.empty());
    }
}

TEST_CASE ("Jam: what your hands played is kept by itself, without the players", "[jam][listen]")
{
    LightInstrument light;
    light.prepare (48000.0);
    light.setOpen (true);
    light.startBand();   // the players play on while the hands rest
    std::vector<float> out (48000);
    const auto seconds = [&] (int n) { for (int i = 0; i < n; ++i) { std::fill (out.begin(), out.end(), 0.0f); light.render (out.data(), out.size()); } };
    seconds (3);
    CHECK (light.getShown().playing);
    CHECK (light.getYourSound().getHeardSamples() == 0);

    light.sing (0, { 60.0f, 60 }, 0.5f, 0.8f);
    seconds (4);
    light.sing (0, { 60.0f, 60 }, 0.5f, 0.0f);
    seconds (8);
    const auto phrase = aurora::analysis::lastPhrase (light.getYourSound().read (30.0), LightInstrument::pauseSeconds, 17.0);
    CHECK (phrase.size() > 3 * 48000);
    CHECK (phrase.size() < 7 * 48000);

    light.setOpen (false);
    seconds (1);
    const auto before = light.getYourSound().getHeardSamples();
    light.sing (0, { 60.0f, 60 }, 0.5f, 0.8f);
    seconds (2);
    CHECK (light.getYourSound().getHeardSamples() == before);   // closed: nothing is heard
}
