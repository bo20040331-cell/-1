// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/JamTape.h"
#include "aurora/jam/LightInstrument.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

using namespace aurora::jam;
using Who = TakePart::Who;

namespace
{
/** The studio without a screen. */
struct Studio
{
    std::unique_ptr<LightInstrument> instrument = std::make_unique<LightInstrument>();
    JamTape tape;
    std::vector<float> out;

    Studio()
    {
        instrument->prepare (48000.0);
        instrument->setOpen (true);
        instrument->stopBand();
        run (0.05);
    }
    void run (double seconds)
    {
        for (int left = (int) (seconds * 48000.0); left > 0; left -= 480)
        {
            out.assign (480, 0.0f);
            instrument->render (out.data(), 480);
            tape.collect (instrument->getTapeFeed());
        }
    }
    void play (int note, double seconds, float loud = 0.6f, std::size_t hand = 0)
    {
        instrument->sing (hand, { (float) note, note }, 0.5f, loud);
        run (seconds);
    }
    void rest (double seconds, std::size_t hand = 0)
    {
        instrument->sing (hand, { 60.0f, 60 }, 0.5f, 0.0f);
        run (seconds);
    }
    double now() const { return instrument->getClock(); }
};

const TakePart* find (const Take& t, Who who, int index)
{
    const auto i = std::find_if (t.parts.begin(), t.parts.end(), [&] (const auto& p) { return p.who == who && p.index == index; });
    return i != t.parts.end() ? &*i : nullptr;
}
}

TEST_CASE ("Tape: what your hand played, with its times and loudness", "[jam][tape]")
{
    Studio s;
    s.play (55, 0.3);                    // before the recording: not on it
    s.rest (0.2);
    s.tape.start (s.now());
    s.rest (0.5);
    s.play (60, 0.5, 0.8f);
    s.play (64, 0.25, 0.4f);
    s.rest (0.25);
    s.play (67, 0.5, 0.8f);
    CHECK (std::abs (s.tape.getRecordedSeconds (s.now()) - 2.0) < 0.05);
    const auto take = s.tape.stop (s.now());   // while the last note still sounds

    REQUIRE (take.parts.size() == 1);
    const auto* mine = find (take, Who::yourHand, (int) VoiceKind::human);
    REQUIRE (mine != nullptr);
    REQUIRE (mine->notes.size() == 3);
    CHECK (take.bpm == 0.0);             // nobody gave a beat
    CHECK (mine->notes[0].pitch == 60);
    CHECK (mine->notes[0].start < 0.001);      // the silence before it is gone
    CHECK (std::abs (mine->notes[0].length - 0.5) < 0.02);
    CHECK (std::abs (mine->notes[1].start - 0.5) < 0.02);
    CHECK (std::abs (mine->notes[2].start - 1.0) < 0.02);
    CHECK (std::abs (mine->notes[2].length - 0.5) < 0.02);
    CHECK (mine->notes[0].velocity > mine->notes[1].velocity + 30);
    CHECK (std::abs (take.seconds - 1.5) < 0.03);
}

TEST_CASE ("Tape: every player on his own track, on the bars and beats", "[jam][tape]")
{
    Studio s;
    s.instrument->setManner (Manner::turns);
    s.tape.start (s.now());
    s.run (0.7);
    s.instrument->startBand();
    s.run (3.0);
    s.play (60, 0.4); s.play (64, 0.4); s.play (67, 0.4);
    s.rest (8.0);
    s.instrument->setVoice (VoiceKind::bass);
    s.play (36, 0.5);
    s.rest (0.1);
    const auto take = s.tape.stop (s.now());

    CHECK (std::abs (take.bpm - 92.0) < 1.0e-9);
    REQUIRE (find (take, Who::yourHand, (int) VoiceKind::human) != nullptr);
    REQUIRE (find (take, Who::yourHand, (int) VoiceKind::bass) != nullptr);
    CHECK (find (take, Who::yourHand, (int) VoiceKind::human)->notes.size() == 3);
    for (std::size_t p = 0; p < numPlayers; ++p)
    {
        const auto* part = find (take, Who::player, (int) p);
        REQUIRE (part != nullptr);
        for (const auto& n : part->notes)
        {
            const auto sixteenths = n.start * 92.0 / 15.0;
            CHECK (std::abs (sixteenths - std::round (sixteenths)) < 0.01);
        }
    }
    const auto* drums = find (take, Who::player, (int) Player::drums);
    CHECK (drums->notes[0].start < 0.001);     // the first kick is the first beat of the first bar
    CHECK (std::any_of (drums->notes.begin(), drums->notes.end(), [] (const auto& n) { return n.pitch == 36 && n.start < 0.001; }));
    for (const auto& part : take.parts)
        for (std::size_t i = 0; i < part.notes.size(); ++i)
            for (std::size_t j = i + 1; j < part.notes.size(); ++j)
                if (part.notes[i].pitch == part.notes[j].pitch)
                    REQUIRE (part.notes[j].start >= part.notes[i].start + part.notes[i].length - 1.0e-9);
}

TEST_CASE ("Tape: begun in the middle of a bar it still sits on the bars", "[jam][tape]")
{
    Studio s;
    s.instrument->startBand();
    const auto bar = 240.0 / 92.0;
    s.run (bar * 1.6);
    s.tape.start (s.now());
    s.run (bar * 2.0);
    const auto take = s.tape.stop (s.now());
    const auto* drums = find (take, Who::player, (int) Player::drums);
    REQUIRE (drums != nullptr);
    CHECK (drums->notes[0].start > bar * 0.5);
    for (const auto& n : drums->notes)
        if (n.pitch == 36)                     // kicks only fall on eighths 0, 4 and 5 of a bar
        {
            const auto inBar = std::fmod (n.start + 1.0e-4, bar) / bar * 16.0;
            CHECK ((inBar < 0.1 || std::abs (inBar - 8.0) < 0.1 || std::abs (inBar - 10.0) < 0.1));
        }
    const auto* pads = find (take, Who::player, (int) Player::strings);
    REQUIRE (pads != nullptr);
    CHECK (pads->notes[0].start > bar * 0.5);  // the chord that sounded already begins with the recording
}

TEST_CASE ("Tape: what was just played can be kept without having pressed record", "[jam][tape]")
{
    Studio s;
    CHECK_FALSE (s.tape.hasJustPlayed());
    CHECK (s.tape.getJustPlayed (s.now()).empty());
    s.play (60, 0.5);
    s.rest (0.5);
    s.play (62, 0.5);
    s.rest (0.1);
    REQUIRE (s.tape.hasJustPlayed());
    CHECK (find (s.tape.getJustPlayed (s.now()), Who::yourHand, 0)->notes.size() == 2);
    CHECK (s.tape.hasJustPlayed());            // until it is safely in the project
    s.tape.taken();
    CHECK_FALSE (s.tape.hasJustPlayed());

    // Something new after a long silence, or after coming back to the studio.
    s.play (60, 0.5);
    s.rest (JamTape::newStretchSeconds + 1.0);
    CHECK (s.tape.hasJustPlayed());
    s.play (72, 0.5);
    s.rest (0.1);
    auto take = s.tape.getJustPlayed (s.now());
    REQUIRE (find (take, Who::yourHand, 0)->notes.size() == 1);
    CHECK (find (take, Who::yourHand, 0)->notes[0].pitch == 72);
    s.tape.beginNewStretch();
    CHECK (s.tape.hasJustPlayed());
    s.play (74, 0.5);
    s.rest (0.1);
    CHECK (find (s.tape.getJustPlayed (s.now()), Who::yourHand, 0)->notes[0].pitch == 74);
}

TEST_CASE ("Tape: it remembers five minutes, a recording is not cut", "[jam][tape]")
{
    for (const bool recorded : { false, true })
    {
        TapeFeed feed;
        JamTape tape;
        if (recorded)
            tape.start (0.0);
        for (int i = 0; i < 4000; ++i)
        {
            TapeEvent e;
            e.kind = i % 2 == 0 ? TapeEvent::Kind::handOn : TapeEvent::Kind::handOff;
            e.sound.pitch = 60 + i % 12;
            e.sound.level = 0.5f;
            e.time = i * 0.25;
            feed.push (e);
            tape.collect (feed);
        }
        const auto take = recorded ? tape.stop (1000.0) : tape.getJustPlayed (1000.0);
        CHECK ((recorded ? take.seconds > 999.0 : take.seconds > 290.0 && take.seconds < 301.0));
    }
}

TEST_CASE ("Tape: an AI player has a track of his own; stopping the players ends their notes", "[jam][tape]")
{
    Studio s;
    s.tape.start (s.now());
    s.instrument->startBand();
    s.instrument->getGuest().setInvited (true);
    s.run (2.0);
    for (const int guest : { 1, 2 })
    {
        Phrase his;
        his.guest = guest;
        his.add ({ guest == 1 ? 72 : 79, 0, 4 });
        his.add ({ 76, 4, 4 });
        REQUIRE (s.instrument->getGuest().answer (his));
        s.run (5.0);
    }
    s.instrument->stopBand();
    s.run (1.0);
    const auto end = s.now() - 1.0;
    const auto take = s.tape.stop (s.now());
    for (const int guest : { 1, 2 })
    {
        const auto* his = find (take, Who::guest, guest);
        REQUIRE (his != nullptr);
        REQUIRE (his->notes.size() == 2);
        CHECK (his->notes[0].pitch == (guest == 1 ? 72 : 79));
        CHECK (std::abs (his->notes[1].start - his->notes[0].start - 60.0 / 92.0) < 0.01);
    }
    CHECK (take.seconds <= end + 0.05);
}

TEST_CASE ("Tape: a slide leaves no crumbs, an empty recording is empty, a full feed counts", "[jam][tape]")
{
    Studio s;
    s.tape.start (s.now());
    s.run (0.5);
    CHECK (s.tape.stop (s.now()).empty());

    s.tape.start (s.now());
    s.play (60, 0.3);
    for (int n = 61; n < 72; ++n)
        s.play (n, 0.01);
    s.play (72, 0.3);
    s.rest (0.05);
    const auto take = s.tape.stop (s.now());
    REQUIRE (take.parts.size() == 1);
    CHECK (take.parts[0].notes.size() == 2);

    auto feed = std::make_unique<TapeFeed>();
    for (std::size_t i = 0; i < TapeFeed::capacity + 9; ++i)
        feed->push ({});
    CHECK (feed->getDropped() == 10);
}
