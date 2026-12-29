// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/voice/Speech.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <numbers>
#include <random>
#include <thread>

using namespace aurora::voice;
using Event = SentenceCutter::Event;

namespace
{
    constexpr double rate = 48000.0;

    /** Seconds of room noise, with a voice-like tone on it. */
    std::vector<float> sound (double seconds, float voice, float noise, double hz = 220.0, double at = rate)
    {
        std::mt19937 random (7);
        std::normal_distribution<float> n (0.0f, 1.0f);
        std::vector<float> s (static_cast<std::size_t> (seconds * at));
        for (std::size_t i = 0; i < s.size(); ++i)
            s[i] = noise * n (random) + voice * static_cast<float> (std::sin (2.0 * std::numbers::pi * hz * static_cast<double> (i) / at));
        return s;
    }

    /** Pushes in device blocks; the last event that was not none. */
    Event push (SentenceCutter& c, const std::vector<float>& s)
    {
        auto last = Event::none;
        for (std::size_t i = 0; i < s.size(); i += 441)
            if (const auto e = c.push (s.data() + i, std::min<std::size_t> (441, s.size() - i)); e != Event::none)
                last = e;
        return last;
    }

    double strength (const std::vector<float>& s, double hz, double at)
    {
        double a = 0.0, b = 0.0;
        for (std::size_t i = 0; i < s.size(); ++i)
        {
            const auto w = 2.0 * std::numbers::pi * hz * static_cast<double> (i) / at;
            a += s[i] * std::sin (w);
            b += s[i] * std::cos (w);
        }
        return 2.0 * std::sqrt (a * a + b * b) / static_cast<double> (s.size());
    }
}

TEST_CASE ("Voice: a sentence is cut out of the room", "[voice]")
{
    for (const float noise : { 0.0f, 0.001f, 0.01f })   // silence, a quiet room, a fan
    {
        SentenceCutter c;
        c.start (rate);
        CHECK (push (c, sound (2.0, 0.0f, noise)) == Event::none);
        CHECK (push (c, sound (0.6, 0.15f, noise)) == Event::started);
        CHECK (push (c, sound (0.6, 0.0f, noise)) == Event::none);      // a breath is not the end
        CHECK (push (c, sound (0.8, 0.15f, noise)) == Event::none);
        CHECK (push (c, sound (1.3, 0.0f, noise)) == Event::finished);
        const auto seconds = static_cast<double> (c.take().size()) / rate;
        CHECK (seconds > 2.0);
        CHECK (seconds < 3.6);
        CHECK (c.take().empty());
    }
}

TEST_CASE ("Voice: a click, a dead microphone and an endless sound", "[voice]")
{
    SentenceCutter c;
    c.start (rate);
    push (c, sound (1.0, 0.0f, 0.001f));
    CHECK (push (c, sound (0.03, 0.5f, 0.0f)) == Event::none);
    CHECK (push (c, sound (1.0, 0.0f, 0.001f)) == Event::none);
    CHECK_FALSE (c.isDead());
    CHECK_FALSE (c.finish());

    c.start (rate);
    push (c, std::vector<float> (static_cast<std::size_t> (rate * 5), 0.0f));
    CHECK (c.isDead());
    CHECK (c.getSecondsWaited() > 4.9);

    c.start (rate);
    push (c, sound (0.5, 0.0f, 0.001f));
    CHECK (push (c, sound (40.0, 0.2f, 0.0f)) == Event::finished);
    CHECK (static_cast<double> (c.take().size()) <= rate * 28.1);

    c.start (rate);   // a microphone that sits beside zero is not a voice
    CHECK (push (c, std::vector<float> (static_cast<std::size_t> (rate * 2), 0.2f)) == Event::none);

    c.start (rate);   // the user presses instead of waiting
    push (c, sound (0.5, 0.0f, 0.001f));
    push (c, sound (0.5, 0.1f, 0.001f));
    CHECK (c.finish());
    CHECK (c.take().size() > static_cast<std::size_t> (rate * 0.5));
}

TEST_CASE ("Voice: another sample rate keeps the voice and folds nothing back", "[voice]")
{
    const auto low = resample (sound (1.0, 0.5f, 0.0f, 1000.0), rate, 16000.0);
    CHECK (low.size() == 16000);
    CHECK (std::abs (strength (low, 1000.0, 16000.0) - 0.5) < 0.01);
    const auto high = resample (sound (1.0, 0.5f, 0.0f, 11000.0), rate, 16000.0);   // would come back as 5000 Hz
    CHECK (strength (high, 5000.0, 16000.0) < 0.005);
    const auto up = resample (sound (1.0, 0.5f, 0.0f, 1000.0, 16000.0), 16000.0, 44100.0);
    CHECK (std::abs (strength (up, 1000.0, 44100.0) - 0.5) < 0.01);
    CHECK (resample ({}, 48000.0, 16000.0).empty());
}

TEST_CASE ("Voice: WAV in memory", "[voice]")
{
    const std::vector<float> s { 0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 3.0f };
    std::vector<float> back;
    double at = 0.0;
    REQUIRE (fromWav (toWav (s, 16000), back, at).wasOk());
    CHECK (at == 16000.0);
    REQUIRE (back.size() == s.size());
    CHECK (std::abs (back[1] - 0.5f) < 0.001f);
    CHECK (back[5] > 0.99f);

    auto wav = toWav (s, 16000);
    for (std::size_t cut = 0; cut < wav.size(); ++cut)
        (void) fromWav (wav.substr (0, cut), back, at);   // never reads past the end
    CHECK (fromWav ("nonsense", back, at).failed());
    wav[34] = 8;
    CHECK (fromWav (wav, back, at).failed());
}

TEST_CASE ("Voice: samples from one thread to another", "[voice]")
{
    auto ring = std::make_unique<SampleRing>();
    constexpr std::size_t total = 1'000'000;
    std::thread writer ([&]
    {
        std::vector<float> block (333);
        for (std::size_t n = 0; n < total;)
        {
            const auto count = std::min (block.size(), total - n);
            for (std::size_t i = 0; i < count; ++i) block[i] = static_cast<float> (n + i);
            n += ring->push (block.data(), count);
        }
    });
    std::size_t next = 0, wrong = 0;
    std::vector<float> out (512);
    while (next < total)
    {
        const auto count = ring->pop (out.data(), out.size());
        for (std::size_t i = 0; i < count; ++i)
            wrong += out[i] != static_cast<float> (next + i);
        next += count;
    }
    writer.join();
    CHECK (wrong == 0);

    const std::vector<float> s (100, 1.0f);
    ring->push (s.data(), s.size());
    ring->clear();
    CHECK (ring->waiting() == 0);
    ring->push (s.data(), 7);
    CHECK (ring->waiting() == 7);
    CHECK (ring->pop (out.data(), out.size()) == 7);
}

TEST_CASE ("Speech: what the ear writes, as a musician meant it", "[voice]")
{
    CHECK (asMusician ("大家改蓝调和弦，用C七F七G七一。") == "大家改蓝调和弦，用C7F7G7。");
    CHECK (asMusician ("Am七、Bb九、F#m七") == "Am7、Bb9、F#m7");
    CHECK (asMusician ("Cmaj七") == "Cmaj7");
    CHECK (asMusician ("大家庭。") == "大家停。");
    CHECK (asMusician ("大家庭") == "大家停");
    for (const char* same : { "", "大家庭的歌", "写一首大家庭。", "鼓打四个小节，停两个小节。", "CD七张", "C 大调", "我有七个", "用 C7 F7", "\xe5\xa4", "C", "C\xe4" })
        CHECK (asMusician (same) == same);
}
