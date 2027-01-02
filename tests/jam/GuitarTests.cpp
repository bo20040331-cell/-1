// SPDX-License-Identifier: AGPL-3.0-only
// The guitar here is made by a formula. Nobody has played into it yet.
#include "aurora/jam/GuitarEar.h"
#include "aurora/jam/LightInstrument.h"
#include "aurora/jam/MidiTap.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <vector>

using namespace aurora::jam;

namespace
{
struct Pluck { int note; double at, length; float level = 0.3f; double ring = 1.6; };

/** Plucked strings: overtones that are a little too high and fade one after the other, and a pick. */
std::vector<float> guitar (const std::vector<Pluck>& plucks, double seconds, double rate, float noise = 0.0005f, float hum = 0.0f, int overtones = 14)
{
    std::vector<float> out ((std::size_t) (seconds * rate), 0.0f);
    std::uint32_t r = 5;
    const auto random = [&r] { r = r * 1664525u + 1013904223u; return (float) (r >> 8) / 8388608.0f - 1.0f; };
    for (const auto& p : plucks)
    {
        const auto hz = 440.0 * std::pow (2.0, (p.note - 69) / 12.0);
        const auto first = (std::size_t) (p.at * rate), n = std::min (out.size() - std::min (out.size(), first), (std::size_t) ((p.length + 0.03) * rate));
        for (int k = 1; k <= overtones && hz * k < 0.45 * rate; ++k)
        {
            const auto f = hz * k * std::sqrt (1.0 + 0.00008 * k * k), a = std::abs (std::sin (std::numbers::pi * k * 0.17)) / k;
            for (std::size_t i = 0; i < n; ++i)
            {
                const auto t = (double) i / rate;
                out[first + i] += p.level * (float) (a * std::sin (2.0 * std::numbers::pi * f * t + k) * std::exp (-t * (0.6 + 0.5 * k) / p.ring)
                                                     * std::min ({ 1.0, t / 0.002, std::max (0.0, (p.length + 0.03 - t) / 0.03) }));
            }
        }
        for (std::size_t i = 0; i < std::min (n, (std::size_t) (0.006 * rate)); ++i)
            out[first + i] += 0.3f * p.level * random();
    }
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] += noise * random() + hum * (float) (std::sin (2.0 * std::numbers::pi * 60.0 * (double) i / rate) + 0.5 * std::sin (2.0 * std::numbers::pi * 180.0 * (double) i / rate));
    return out;
}

struct Note { int note; double from, to; };

std::vector<Note> hear (const std::vector<float>& sound, double rate, std::size_t block = 256)
{
    GuitarEar ear;
    ear.prepare (rate);
    std::vector<Note> notes;
    for (std::size_t i = 0; i < sound.size(); i += block)
        ear.process (sound.data() + i, std::min (block, sound.size() - i), [&] (GuitarEar::Heard h, double at)
        {
            CHECK (h.loudness >= 0.0f);
            CHECK (h.loudness <= 1.0f);
            const auto now = (double) i / rate + at;
            if (h.picked)
                notes.push_back ({ h.note, now, now });
            else if (! notes.empty())
                notes.back().to = now;
        });
    std::erase_if (notes, [] (const Note& n) { return n.to - n.from < 0.05; });
    return notes;
}

std::vector<int> names (const std::vector<Note>& notes)
{
    std::vector<int> v;
    for (const auto& n : notes)
        v.push_back (n.note);
    return v;
}
} // namespace

TEST_CASE ("Guitar: every note from the low E to the high one is heard, at every rate", "[jam][guitar]")
{
    for (const auto rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
        for (int note = GuitarEar::lowest; note <= GuitarEar::highest; note += rate == 48000.0 ? 1 : 5)
        {
            INFO ("note " << note << " at " << rate);
            const auto got = hear (guitar ({ { note, 0.1, 0.5 } }, 0.9, rate), rate);
            REQUIRE (names (got) == std::vector<int> { note });
            CHECK (got[0].from - 0.1 < 0.09);
            CHECK (std::abs (got[0].to - 0.6) < 0.15);
        }
}

TEST_CASE ("Guitar: a quick line, the same note twice, loud and soft", "[jam][guitar]")
{
    const std::vector<int> line { 64, 67, 69, 69, 71, 69, 67, 64, 62, 64, 52, 55, 57, 57, 76, 74 };
    for (const auto level : { 0.9f, 0.3f, 0.03f })
        for (const auto each : { 0.5, 0.25, 0.14 })
        {
            INFO ("level " << level << " each " << each);
            std::vector<Pluck> p;
            for (std::size_t i = 0; i < line.size(); ++i)
                p.push_back ({ line[i], 0.1 + each * (double) i, each * 0.95, level * (i % 2 == 0 ? 1.0f : 0.6f) });
            CHECK (names (hear (guitar (p, 0.5 + each * (double) line.size(), 48000.0), 48000.0)) == line);
        }
}

TEST_CASE ("Guitar: hum, noise and silence are not music; over them a guitar still is", "[jam][guitar]")
{
    CHECK (hear (std::vector<float> (96000, 0.0f), 48000.0).empty());
    CHECK (hear (guitar ({}, 4.0, 48000.0, 0.02f), 48000.0).empty());
    CHECK (hear (guitar ({}, 4.0, 48000.0, 0.0005f, 0.01f), 48000.0).size() <= 1);
    const auto got = hear (guitar ({ { 57, 1.5, 0.5 }, { 60, 2.0, 0.5 }, { 64, 2.5, 0.5 } }, 3.5, 48000.0, 0.002f, 0.01f), 48000.0);
    REQUIRE (got.size() >= 3);
    CHECK (names ({ got.end() - 3, got.end() }) == std::vector<int> { 57, 60, 64 });
    auto broken = guitar ({ { 57, 0.5, 0.5 } }, 1.2, 48000.0);
    broken[10] = std::nanf ("");
    broken[11] = INFINITY;
    CHECK (names (hear (broken, 48000.0)) == std::vector<int> { 57 });
}

TEST_CASE ("Guitar: a trembling or bent string is one note, a strummed chord is not a tune", "[jam][guitar]")
{
    std::vector<float> trembling (72000, 0.0f);
    double phase = 0.0;
    for (std::size_t i = 4800; i < trembling.size(); ++i)
    {
        const auto t = (double) (i - 4800) / 48000.0;
        phase += 440.0 * std::pow (2.0, 0.35 * std::sin (2.0 * std::numbers::pi * 5.5 * t) / 12.0) / 48000.0;
        for (int k = 1; k < 8; ++k)
            trembling[i] += (float) (0.2 / k * std::sin (2.0 * std::numbers::pi * k * phase) * std::exp (-t) * std::min (1.0, t / 0.002));
    }
    CHECK (names (hear (trembling, 48000.0)) == std::vector<int> { 69 });

    std::vector<Pluck> chords;
    for (int bar = 0; bar < 8; ++bar)
    {
        int string = 0;
        for (const auto n : bar % 2 == 0 ? std::array { 40, 47, 52, 56, 59, 64 } : std::array { 45, 52, 57, 61, 64, 69 })
            chords.push_back ({ n, 0.1 + 0.5 * bar + 0.008 * string++, 0.45, 0.15f });
    }
    const auto got = hear (guitar (chords, 4.3, 48000.0), 48000.0);
    INFO (got.size());
    CHECK (got.size() <= 16);           // at most two wrong notes a strum, not a flood
}

TEST_CASE ("Guitar: what rings on is not playing any more", "[jam][guitar]")
{
    const auto got = hear (guitar ({ { 52, 0.1, 6.0, 0.5f, 50.0 } }, 6.2, 48000.0), 48000.0);
    REQUIRE (got.size() == 1);
    CHECK (got[0].to < 1.5);
}

TEST_CASE ("Guitar: the key is found, and kept while it still fits", "[jam][guitar]")
{
    const auto play = [] (KeyEar& e, std::initializer_list<int> notes, int times)
    {
        for (int k = 0; k < times; ++k)
            for (const auto n : notes)
                for (int i = 0; i < 10; ++i)
                    e.hear (n, i == 0, 0.03);
    };
    KeyEar e;
    CHECK_FALSE (e.get());
    play (e, { 64, 66, 68, 71, 73, 68, 64 }, 2);                // E major
    CHECK (e.get() == Key { 4, false });
    play (e, { 66 }, 1);
    CHECK (e.get() == Key { 4, false });
    play (e, { 57, 60, 62, 64, 65, 64, 60, 57 }, 8);            // A minor
    CHECK (e.get() == Key { 9, true });
}

TEST_CASE ("Guitar: you play, they begin, and a guitar answers in your key", "[jam][guitar]")
{
    for (const auto rate : { 44100.0, 48000.0 })
        for (const auto block : { std::size_t { 64 }, std::size_t { 480 }, std::size_t { 2048 } })
        {
            INFO (rate << " " << block);
            auto light = std::make_unique<LightInstrument>();
            light->prepare (rate);
            light->setOpen (true);
            light->setManner (Manner::turns);
            light->setGuitarEar (true);
            std::vector<Pluck> p;
            double t = 0.2;
            for (const auto n : { 64, 68, 71, 73, 71, 68, 66, 64 })     // E major
                p.push_back ({ n, t, 0.3 }), t += 0.32;
            const auto sound = guitar (p, 9.0, rate);
            std::vector<TapeEvent> answer;
            bool early = false;
            std::vector<int> tape;
            int held = 0;
            int shown = -1;
            for (std::size_t i = 0; i + block <= sound.size(); i += block)
            {
                std::vector<float> out (block, 0.0f);
                light->hearInput (sound.data() + i, block);
                light->render (out.data(), block);
                for (const auto v : out)
                    REQUIRE (std::abs (v) <= 1.0f);
                if (const auto k = light->takeHeardKey())
                    light->setKey (*k);
                shown = std::max (shown, light->getShown().heardNote);
                while (const auto e = light->getTapeFeed().pop())
                {
                    if (e->kind == TapeEvent::Kind::handOn)
                        tape.push_back (e->sound.pitch), ++held;
                    if (e->kind == TapeEvent::Kind::handOff)
                        --held;
                    if (e->kind == TapeEvent::Kind::sound && e->sound.kind == Sound::Kind::soloGuitar)
                    {
                        early = early || e->time < t;
                        answer.push_back (*e);
                    }
                }
            }
            CHECK (shown == 73);
            CHECK (tape == std::vector<int> { 64, 68, 71, 73, 71, 68, 66, 64 });
            CHECK (held == 0);
            CHECK (light->getYourSound().getHeardSamples() > (std::uint64_t) (2.0 * rate));
            CHECK (light->getKey() == Key { 4, false });
            CHECK_FALSE (early);                                // they let you finish
            REQUIRE (answer.size() >= 2);
            CHECK (answer.front().time < t + 1.6);              // and do not keep you waiting
            for (const auto& e : answer)
            {
                CHECK (e.sound.pitch >= 40);
                CHECK (e.sound.pitch <= 84);
                CHECK (Key { 4, false }.contains (e.sound.pitch));
            }
        }
}

TEST_CASE ("Guitar: off means deaf, and the band stays as it was", "[jam][guitar]")
{
    LightInstrument light;
    light.prepare (48000.0);
    light.setOpen (true);
    const auto sound = guitar ({ { 64, 0.1, 0.5 }, { 67, 0.6, 0.5 } }, 1.5, 48000.0);
    std::vector<float> out (sound.size(), 0.0f);
    const auto play = [&]
    {
        for (std::size_t i = 0; i + 512 <= sound.size(); i += 512)
        {
            light.hearInput (sound.data() + i, 512);
            light.render (out.data() + i, 512);
        }
    };
    play();
    CHECK_FALSE (light.getShown().playing);
    CHECK (light.getYourSound().getHeardSamples() == 0);
    CHECK_FALSE (light.takeHeardKey());

    light.setGuitarEar (true);
    light.stopBand();
    light.render (out.data(), 128);
    play();
    CHECK_FALSE (light.getShown().playing);                     // told to wait, they wait
    light.setOpen (false);
    light.hearInput (sound.data(), sound.size());
    CHECK (light.getShown().heardNote == -1);
    CHECK (light.getGuitarNotes() == 2);                        // while it listened, and not before
    CHECK (light.getGuitarPeak() > 0.05f);
    light.setGuitarEar (false);
    light.setGuitarEar (true);
    CHECK (light.getGuitarNotes() == 0);
}

TEST_CASE ("Guitar: its own sound is in tune, fades and ends", "[jam][guitar]")
{
    CHECK (playerOf (Sound::Kind::soloGuitar) == Player::strings);
    for (const auto note : { 52, 64, 79 })
    {
        PlayerSounds s;
        std::vector<float> out (48000, 0.0f);
        s.play ({ Sound::Kind::soloGuitar, note, 0.7f, 0.5f }, 48000.0f);
        s.render (out.data(), out.size(), 48000.0f);
        CHECK (s.countSounding() == 0);
        CHECK (names (hear (out, 48000.0)) == std::vector<int> { note });
        const auto loudest = std::abs (*std::max_element (out.begin(), out.end(), [] (float a, float b) { return std::abs (a) < std::abs (b); }));
        CHECK (loudest > 0.1f);
        CHECK (loudest < 1.0f);
    }
}

TEST_CASE ("Guitar: what leaks from the speakers into the microphone is not you", "[jam][guitar]")
{
    for (const auto leak : { 0.1f, 0.3f })
    {
        auto light = std::make_unique<LightInstrument>();
        light->prepare (48000.0);
        light->setOpen (true);
        light->setGuitarEar (true);
        std::vector<Pluck> p;
        const std::vector<int> mine { 64, 67, 69, 72, 69, 67 };
        for (std::size_t i = 0; i < mine.size(); ++i)
            p.push_back ({ mine[i], 0.2 + 0.32 * (double) i, 0.3 });
        auto sound = guitar (p, 20.0, 48000.0);
        int wrong = 0, answers = 0;
        for (std::size_t i = 0; i + 256 <= sound.size(); i += 256)
        {
            std::array<float, 256> out {};
            light->hearInput (sound.data() + i, 256);
            light->render (out.data(), out.size());
            for (std::size_t k = 0; k < 256 && i + k + 960 < sound.size(); ++k)
                sound[i + k + 960] += leak * out[k];             // 20 ms later
            while (const auto e = light->getTapeFeed().pop())
            {
                wrong += e->kind == TapeEvent::Kind::handOn && e->time > 2.3;
                answers += e->kind == TapeEvent::Kind::sound && e->sound.kind == Sound::Kind::soloGuitar;
            }
        }
        INFO ("leak " << leak);
        CHECK (answers > 3);
        CHECK (wrong <= 1);
    }
}

TEST_CASE ("Guitar: on the tape you and the guitarist have a part of your own, not the voice's nor the strings'", "[jam][guitar]")
{
    TapeFeed feed;
    const auto tell = [&feed] (TapeEvent::Kind kind, int hand, Sound sound, double time)
    {
        TapeEvent e;
        e.kind = kind;
        e.hand = hand;
        e.sound = sound;
        e.time = time;
        feed.push (e);
    };
    tell (TapeEvent::Kind::handOn, 0, { Sound::Kind::kick, 60, 0.1f, 0.5f }, 1.0);
    tell (TapeEvent::Kind::handOff, 0, { Sound::Kind::kick, 60, 0.1f, 0.5f }, 1.5);
    tell (TapeEvent::Kind::handOn, TapeEvent::guitarHand, { Sound::Kind::kick, 52, 0.1f, 0.5f }, 2.0);
    tell (TapeEvent::Kind::handOff, TapeEvent::guitarHand, { Sound::Kind::kick, 52, 0.1f, 0.5f }, 2.5);
    tell (TapeEvent::Kind::sound, 0, { Sound::Kind::pad, 64, 0.5f, 0.3f }, 3.0);
    tell (TapeEvent::Kind::sound, 0, { Sound::Kind::soloGuitar, 67, 0.5f, 0.3f }, 3.0);
    JamTape tape;
    tape.collect (feed);
    const auto take = tape.getJustPlayed (5.0);
    REQUIRE (take.parts.size() == 4);
    CHECK (take.parts[0].index == (int) VoiceKind::human);
    CHECK (take.parts[1].index == TakePart::yourGuitar);
    CHECK (take.parts[1].who == TakePart::Who::yourHand);
    CHECK (take.parts[1].notes.at (0).pitch == 52);
    CHECK (take.parts[2].index == (int) Player::strings);
    CHECK (take.parts[3].index == TakePart::guitarist);
    CHECK (take.parts[3].who == TakePart::Who::player);
}
