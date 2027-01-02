// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/analysis/Listen.h"

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <limits>
#include <numbers>
#include <thread>

using namespace aurora::analysis;

namespace
{
    std::vector<float> sine (double hz, double amplitude, double seconds, double rate = 48000.0)
    {
        std::vector<float> out (static_cast<std::size_t> (seconds * rate));
        for (std::size_t i = 0; i < out.size(); ++i)
            out[i] = static_cast<float> (amplitude * std::sin (2.0 * std::numbers::pi * hz * static_cast<double> (i) / rate));
        return out;
    }
}

TEST_CASE ("Listening back: loud, quiet, low, high, left and right", "[analysis][listen]")
{
    const auto bass = sine (60.0, 0.5, 2.0), hat = sine (8000.0, 0.5, 2.0);
    const std::vector<float> none (bass.size(), 0.0f);

    auto r = describeSound (bass, bass, 48000.0);
    CHECK_FALSE (r.silent);
    CHECK (std::abs (r.loudnessDb + 9.03) < 0.1);
    CHECK (std::abs (r.peakDb + 6.02) < 0.1);
    CHECK (r.lowShare > 0.7);
    CHECK (std::abs (r.balance) < 0.01);
    CHECK (r.stepDb.size() == 4);
    CHECK (r.clippedSamples == 0);

    r = describeSound (hat, none, 48000.0);
    CHECK (r.highShare > 0.7);
    CHECK (r.balance < -0.99);

    CHECK (describeSound (sine (440.0, 1.5, 0.1), sine (440.0, 1.5, 0.1), 48000.0).clippedSamples > 100);
}

TEST_CASE ("Listening back: nothing, and broken sound", "[analysis][listen]")
{
    const std::vector<float> none (48000, 0.0f);
    CHECK (describeSound (none, none, 48000.0).silent);
    CHECK (describeSound ({}, {}, 48000.0).silent);
    CHECK (describeSound (none, none, 0.0).seconds == 0.0);
    std::vector<float> bad (100, std::numeric_limits<float>::quiet_NaN());
    CHECK (describeSound (bad, bad, 48000.0).silent);
}

TEST_CASE ("Output history: the last seconds, across the wrap, and not wiped by silence", "[analysis][listen]")
{
    auto history = std::make_unique<OutputHistory>();
    CHECK (history->read (5.0).left.empty());

    history->prepare (48000.0);
    std::vector<float> block (480);
    std::size_t n = 0;
    const auto play = [&] (double seconds)
    {
        for (int b = 0; b < static_cast<int> (seconds * 100.0); ++b)
        {
            for (auto& s : block) s = static_cast<float> (n++ % 1000) / 1000.0f + 0.001f;
            history->push (block.data(), block.data(), block.size());
        }
    };
    play (60.0);   // more than it holds
    auto heard = history->read (1.0);
    REQUIRE (heard.left.size() == 48000);
    for (std::size_t i = 0; i < heard.left.size(); i += 997)
        CHECK (std::abs (heard.left[i] - (static_cast<float> ((n - 48000 + i) % 1000) / 1000.0f + 0.001f)) < 1.0e-6f);

    // A minute of silence after the last note: at most two seconds of it are kept.
    const std::vector<float> none (480, 0.0f);
    for (int b = 0; b < 6000; ++b) history->push (none.data(), none.data(), none.size());
    heard = history->read (3.0);
    CHECK (heard.left.front() > 0.0f);

    history->prepare (44100.0);
    CHECK (history->read (5.0).left.empty());
    CHECK (history->read (std::numeric_limits<double>::infinity()).left.empty());
}

TEST_CASE ("Output history: reading while the audio runs", "[analysis][listen]")
{
    auto history = std::make_unique<OutputHistory>();
    history->prepare (48000.0);
    std::atomic<bool> stop { false };
    std::thread audio ([&]
    {
        const std::vector<float> block (256, 0.25f);
        while (! stop) history->push (block.data(), block.data(), block.size());
    });
    for (int i = 0; i < 20; ++i)
        for (const auto s : history->read (0.5).left)
            if (std::abs (s - 0.25f) > 0.0f) FAIL_CHECK ("torn sample");
    stop = true;
    audio.join();
}

TEST_CASE ("The last phrase: no silence after it, nothing from before a long pause", "[analysis][listen]")
{
    const auto join = [] (std::initializer_list<std::vector<float>> parts)
    {
        StereoAudio a;
        a.sampleRate = 48000.0;
        for (const auto& p : parts) a.left.insert (a.left.end(), p.begin(), p.end());
        a.right = a.left;
        return a;
    };
    const std::vector<float> second (48000, 0.0f), three (3 * 48000, 0.0f);
    const auto tone = sine (440.0, 0.5, 2.0);
    const auto seconds = [] (const std::vector<float>& v) { return static_cast<double> (v.size()) / 48000.0; };

    CHECK (lastPhrase (join ({}), 2.0, 17.0).empty());
    CHECK (lastPhrase (join ({ three }), 2.0, 17.0).empty());
    CHECK (std::abs (seconds (lastPhrase (join ({ tone, three }), 2.0, 17.0)) - 2.0) < 0.01);
    CHECK (std::abs (seconds (lastPhrase (join ({ tone, second, tone, three }), 2.0, 17.0)) - 5.0) < 0.01);   // a breath
    CHECK (std::abs (seconds (lastPhrase (join ({ tone, three, tone, second }), 2.0, 17.0)) - 2.0) < 0.01);   // something else
    CHECK (std::abs (seconds (lastPhrase (join ({ sine (440.0, 0.5, 30.0) }), 2.0, 17.0)) - 17.0) < 0.01);
}

TEST_CASE ("Output history of one side, with longer pauses, counts what sounded", "[analysis][listen]")
{
    OutputHistory h (true, 6.0);
    h.prepare (96000.0);
    const auto tone = sine (440.0, 0.5, 1.0, 96000.0);
    const std::vector<float> silent (96000, 0.0f);
    for (int i = 0; i < 20; ++i) h.push (tone.data(), tone.data(), tone.size());
    CHECK (h.read (17.0).left.size() == 17u * 96000u);   // also at a high rate
    CHECK (h.read (17.0).right == h.read (17.0).left);
    const auto heard = h.getHeardSamples();
    for (int i = 0; i < 9; ++i) h.push (silent.data(), silent.data(), silent.size());
    CHECK (h.getHeardSamples() == heard);
    const auto after = h.read (7.0).left;
    CHECK (after[96000 / 2 + 50] != 0.0f);   // six of the nine silent seconds were kept
    CHECK (after[96000 * 3 / 2] == 0.0f);
}
