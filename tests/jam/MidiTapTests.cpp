// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/LightInstrument.h"
#include "aurora/jam/MidiTap.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <vector>

using namespace aurora::jam;

TEST_CASE ("MIDI out: sounds become General MIDI notes on fixed channels", "[jam][midi]")
{
    CHECK (toMidi ({ Sound::Kind::kick, 0, 0.1f, 1.0f }).channel == 10);
    CHECK (toMidi ({ Sound::Kind::kick, 0, 0.1f, 1.0f }).note == 36);
    CHECK (toMidi ({ Sound::Kind::snare, 0, 0.1f, 0.5f }).note == 38);
    CHECK (toMidi ({ Sound::Kind::hat, 0, 0.1f, 0.5f }).note == 42);

    const auto piano = toMidi ({ Sound::Kind::soloPiano, 67, 0.4f, 0.5f });
    CHECK (piano.channel == 1);
    CHECK (piano.note == 67);
    CHECK (piano.velocity == 64);
    CHECK (piano.seconds == 0.4f);
    CHECK (toMidi ({ Sound::Kind::bass, 40, 0.3f, 0.8f }).channel == 2);
    CHECK (toMidi ({ Sound::Kind::pad, 60, 2.0f, 0.3f }).channel == 3);

    // Out of range in, in range out.
    const auto wild = toMidi ({ Sound::Kind::piano, 300, -1.0f, 5.0f });
    CHECK (wild.note == 127);
    CHECK (wild.velocity == 127);
    CHECK (wild.seconds >= 0.02);
    CHECK (toMidi ({ Sound::Kind::piano, 60, NAN, NAN }).velocity == 1);
    CHECK (toMidi ({ Sound::Kind::piano, 60, NAN, 0.5f }).seconds == 0.1);

    CHECK (playerOf (Sound::Kind::hat) == Player::drums);
    CHECK (playerOf (Sound::Kind::soloBass) == Player::bass);
    CHECK (playerOf (Sound::Kind::soloStrings) == Player::strings);
}

TEST_CASE ("MIDI out: the tap keeps order and drops only when full", "[jam][midi]")
{
    auto tap = std::make_unique<MidiTap>();
    CHECK_FALSE (tap->pop());
    for (int i = 0; i < 10; ++i)
        CHECK (tap->push ({ Sound::Kind::piano, 60 + i, 0.1f, 0.5f }, i));
    for (int i = 0; i < 10; ++i)
    {
        const auto e = tap->pop();
        REQUIRE (e);
        CHECK (e->sound.pitch == 60 + i);
        CHECK (e->time == i);
    }
    CHECK_FALSE (tap->pop());

    std::size_t pushed = 0;
    while (tap->push ({}, 0.0))
        ++pushed;
    CHECK (pushed == MidiTap::capacity - 1);
    CHECK (tap->getDropped() == 1);
}

TEST_CASE ("MIDI out: the instrument sends the chosen players and can leave them to the MIDI instrument", "[jam][midi]")
{
    auto instrument = std::make_unique<LightInstrument>();
    auto tap = std::make_unique<MidiTap>();
    instrument->prepare (48000.0);
    std::vector<float> out;
    const auto render = [&] (double seconds)
    {
        out.assign ((std::size_t) (seconds * 48000.0), 0.0f);
        for (std::size_t at = 0; at < out.size(); at += 480)
            instrument->render (out.data() + at, 480);
    };
    const auto drain = [&]
    {
        std::set<Player> who;
        while (auto e = tap->pop())
            who.insert (playerOf (e->sound.kind));
        return who;
    };
    const auto play = [&]
    {
        instrument->sing (0, { 60.0f, 60 }, 0.5f, 0.7f);
        render (0.4);
        instrument->sing (0, { 64.0f, 64 }, 0.5f, 0.7f);
        render (0.4);
        instrument->sing (0, { 64.0f, 64 }, 0.5f, 0.0f);
        render (3.0);
    };

    instrument->setOpen (true);
    instrument->setMidiTap (tap.get());

    SECTION ("chosen but no port open: nothing is sent, and AURORA plays them all itself")
    {
        // As AURORA starts: the piano is chosen for sending, "replace" is on, nobody is listening.
        for (auto p : { Player::bass, Player::drums, Player::strings })
            instrument->setPlayer (p, false);
        tap->setSent (0xF);
        instrument->startBand();
        double loudest = 0.0;
        for (int i = 0; i < 8; ++i)
        {
            render (1.0);
            for (const auto v : out) loudest = std::max (loudest, (double) std::abs (v));
        }
        CHECK (loudest > 0.01);
        CHECK (drain().empty());

        // A port opens and closes again: the piano goes out, then comes back.
        tap->setListening (true);
        render (6.0);
        CHECK (drain().count (Player::piano) == 1);
        tap->setListening (false);
        loudest = 0.0;
        for (int i = 0; i < 8; ++i)
        {
            render (1.0);
            for (const auto v : out) loudest = std::max (loudest, (double) std::abs (v));
        }
        CHECK (loudest > 0.01);
        CHECK (drain().empty());
    }

    tap->setListening (true);
    SECTION ("nothing chosen: nothing sent")
    {
        play();
        CHECK (drain().empty());
    }

    SECTION ("drums and piano chosen: only they are sent")
    {
        tap->setSent ((1u << (int) Player::drums) | (1u << (int) Player::piano));
        play();
        const auto who = drain();
        CHECK (who.count (Player::drums) == 1);
        CHECK_FALSE (who.count (Player::bass));
        CHECK_FALSE (who.count (Player::strings));
    }

    SECTION ("replaced: the sent players are silent inside AURORA")
    {
        // Only the drums play; with all of them sent and replaced, AURORA's own band is silent.
        for (auto p : { Player::bass, Player::piano, Player::strings })
            instrument->setPlayer (p, false);
        tap->setSent (0xF);
        tap->setReplace (true);
        instrument->sing (0, { 60.0f, 60 }, 0.5f, 0.0f);
        instrument->startBand();
        render (2.0);
        double square = 0.0;
        for (auto v : out) square += (double) v * v;
        CHECK (std::sqrt (square / (double) out.size()) < 1.0e-4);
        CHECK (drain().count (Player::drums) == 1);
    }

    instrument->setMidiTap (nullptr);
}
