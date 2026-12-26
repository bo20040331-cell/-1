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
