// SPDX-License-Identifier: AGPL-3.0-only
// The live jam's body with brains that are slow, silent or wrong (docs/JAM.md).
#include "aurora/jam/JamBody.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <thread>

using namespace aurora::jam;

namespace
{
    /** Decides every beat 0.8 periods ahead. `delay (beat time)` holds an answer back. */
    class ScriptedBrain : public BeatSource
    {
    public:
        ScriptedBrain (double sampleRate, double beatPeriod, std::function<double (double)> holdBack = {})
            : rate (sampleRate), period (beatPeriod), delay (std::move (holdBack)) {}

        std::vector<Beat> process (const float*, int n) override
        {
            samples += n;
            const double now = static_cast<double> (samples) / rate;
            std::vector<Beat> out;
            for (;;)
            {
                const double time = 1.0 + index * period;
                if (now < time - 0.8 * period + (delay ? delay (time) : 0.0))
                    break;
                out.push_back ({ time, index++ % 4 == 0, now, period });
            }
            return out;
        }
        bool tap (double) override          { return false; }
        int tapsHeard() const override      { return 4; }
        void reset() override               {}

    private:
        double rate, period;
        std::function<double (double)> delay;
        long long samples = 0;
        int index = 0;
    };

    /** Runs without a sound card and returns the left output. */
    std::vector<float> play (JamBody& body, double rate, double seconds, int block, const std::vector<float>* guitar = nullptr)
    {
        const auto total = static_cast<std::size_t> (rate * seconds);
        std::vector<float> left (total + static_cast<std::size_t> (block)), right (left.size()), silence (static_cast<std::size_t> (block));
        for (std::size_t at = 0; at < total; at += static_cast<std::size_t> (block))
        {
            float* out[] { left.data() + at, right.data() + at };
            const bool has = guitar != nullptr && at + static_cast<std::size_t> (block) <= guitar->size();
            body.audioBlock (has ? guitar->data() + at : silence.data(), out, 2, block);
            body.serveBrain();
        }
        return left;
    }

    /** Every hit (beats and the hats between them): suddenly much louder than the 5 ms before. */
    std::vector<double> findHits (const std::vector<float>& x, double rate)
    {
        const auto before = static_cast<std::size_t> (0.005 * rate);
        std::vector<double> found;
        std::size_t i = before;
        while (i < x.size())
        {
            float level = 0.0f;
            for (std::size_t j = i - before; j < i; ++j)
                level = std::max (level, std::abs (x[j]));
            if (std::abs (x[i]) > std::max (0.02f, 1.5f * level))
            {
                found.push_back (static_cast<double> (i) / rate);
                i += static_cast<std::size_t> (0.1 * rate);
            }
            else
                ++i;
        }
        return found;
    }

    double longestGap (const std::vector<double>& t)
    {
        double g = 0.0;
        for (std::size_t i = 1; i < t.size(); ++i)
            g = std::max (g, t[i] - t[i - 1]);
        return g;
    }
}

TEST_CASE ("Jam body plays each beat on time at every buffer size and sample rate", "[jam]")
{
    for (double rate : { 44100.0, 48000.0, 96000.0 })
        for (int block : { 64, 128, 256, 512, 1024 })
        {
            INFO (rate << " Hz, " << block << " samples");
            const double latency = 0.037;
            JamBody body (std::make_unique<ScriptedBrain> (rate, 1.0), { rate, latency, false });
            const auto beats = findHits (play (body, rate, 10.0, block), rate);   // hats fall between the beats
            REQUIRE (beats.size() >= 16);
            for (std::size_t i = 0; i < 16; ++i)
                CHECK (std::abs (beats[i] - (1.0 - latency + 0.5 * static_cast<double> (i))) < 0.002);
            CHECK (body.getStatus().beatsCountedAlone == 0);
        }
}

TEST_CASE ("Jam body keeps playing while the brain is late", "[jam]")
{
    for (double late : { 0.1, 0.3, 0.6 })
    {
        INFO (late << " s late");
        constexpr double rate = 48000.0;
        // Only after the first bars: the first beat has to arrive in time.
        JamBody body (std::make_unique<ScriptedBrain> (rate, 0.5, [late] (double t) { return t > 3.0 ? late : 0.0; }), { rate, 0.02, false });
        const auto beats = findHits (play (body, rate, 20.0, 256), rate);
        CHECK (longestGap (beats) < 0.26);   // beat, hat, beat, hat
        CHECK (body.getStatus().beatsPlayed >= 37);
    }
}

TEST_CASE ("Jam body counts on alone and rejoins a brain that comes back somewhere else", "[jam]")
{
    // Away for five seconds. Meanwhile the player moved by 40 % of a beat.
    class Away : public ScriptedBrain
    {
    public:
        using ScriptedBrain::ScriptedBrain;
        std::vector<Beat> process (const float* x, int n) override
        {
            auto beats = ScriptedBrain::process (x, n);
            std::vector<Beat> out;
            for (auto& b : beats)
            {
                if (b.time > 5.0) b.time += 0.2;
                if (b.time < 5.0 || b.time > 10.0) out.push_back (b);
            }
            return out;
        }
    };

    constexpr double rate = 48000.0;
    JamBody body (std::make_unique<Away> (rate, 0.5), { rate, 0.0, false });
    const auto beats = findHits (play (body, rate, 20.0, 256), rate);
    CHECK (longestGap (beats) < 0.55);   // one longer beat where it rejoins
    CHECK (body.getStatus().beatsCountedAlone >= 8);

    // Two bars (4 s) after it is back, every hit is on the brain's beat or its half.
    for (double t : beats)
        if (t > 14.2 && t < 19.5)
        {
            const double position = std::fmod (t - 1.2, 0.25);
            CHECK (std::min (position, 0.25 - position) < 0.005);
        }
}

TEST_CASE ("Jam body rejects impossible, old and repeated answers", "[jam]")
{
    class Confused : public ScriptedBrain
    {
    public:
        using ScriptedBrain::ScriptedBrain;
        std::vector<Beat> process (const float* x, int n) override
        {
            auto out = ScriptedBrain::process (x, n);
            if (! out.empty())
            {
                constexpr double nan = std::numeric_limits<double>::quiet_NaN(), infinite = std::numeric_limits<double>::infinity();
                const auto good = out.back();
                for (const Beat& bad : { Beat { nan, false, 0, 0.5 }, Beat { infinite, false, 0, 0.5 }, Beat { good.time, false, 0, 0.0 },
                                         Beat { good.time, false, 0, nan }, Beat { good.time - 2.0, false, 0, 0.5 }, good })
                    out.push_back (bad);
                out.insert (out.begin(), Beat { -1.0, false, 0, 0.5 });
            }
            return out;
        }
    };

    constexpr double rate = 48000.0;
    JamBody clean (std::make_unique<ScriptedBrain> (rate, 0.5), { rate, 0.0, false });
    JamBody confused (std::make_unique<Confused> (rate, 0.5), { rate, 0.0, false });
    CHECK (play (clean, rate, 10.0, 256) == play (confused, rate, 10.0, 256));
    CHECK (confused.getStatus().answersRejected >= 7 * 17);
}

TEST_CASE ("Jam body: four strums on the guitar start the fake brain", "[jam]")
{
    constexpr double rate = 48000.0;
    std::vector<float> guitar (static_cast<std::size_t> (rate * 12));
    for (int strum = 0; strum < 4; ++strum)
        for (std::size_t i = 0; i < 9600; ++i)
            guitar[static_cast<std::size_t> ((0.5 + 0.5 * strum) * rate) + i] += static_cast<float> (0.4 * std::sin (0.0288 * static_cast<double> (i)) * std::exp (-static_cast<double> (i) / 4800.0));

    std::vector<double> reference;
    for (int block : { 64, 480, 1024 })
    {
        JamBody body (std::make_unique<FakeBeatSource> (rate), { rate, 0.0, false });
        const auto beats = findHits (play (body, rate, 10.0, block, &guitar), rate);
        CHECK (body.getStatus().tapsHeard == 4);
        CHECK (std::abs (body.getStatus().bpm - 120.0) < 3.0);
        REQUIRE (beats.size() > 20);
        CHECK (std::abs (beats[0] - 2.5) < 0.03);
        if (reference.empty()) reference = beats;
        for (std::size_t i = 0; i < 20; ++i)
            CHECK (std::abs (beats[i] - reference[i]) < 0.002);
    }
}

TEST_CASE ("Jam body: half an hour without drift, bursts or lost sound", "[jam]")
{
    constexpr double rate = 48000.0;
    JamBody body (std::make_unique<ScriptedBrain> (rate, 0.5), { rate, 0.01, false });
    std::vector<float> left (512), right (512), silence (512);
    float loudest = 0.0f;
    for (int b = 0; b < static_cast<int> (1800 * rate / 512); ++b)
    {
        std::fill (left.begin(), left.end(), 0.0f);
        std::fill (right.begin(), right.end(), 0.0f);
        float* out[] { left.data(), right.data() };
        body.audioBlock (silence.data(), out, 2, 512);
        body.serveBrain();
        for (float v : left) loudest = std::max (loudest, std::abs (v));
    }
    const auto status = body.getStatus();
    CHECK (std::abs (status.beatsPlayed - 3598) <= 1);
    CHECK (status.beatsCountedAlone == 0);
    CHECK_FALSE (status.brainLost);
    CHECK (loudest < 1.0f);
}

TEST_CASE ("Jam body never waits for a brain that hangs", "[jam]")
{
    class Hanging : public ScriptedBrain
    {
    public:
        using ScriptedBrain::ScriptedBrain;
        std::vector<Beat> process (const float* x, int n) override
        {
            if (++calls == 200)
                std::this_thread::sleep_for (std::chrono::milliseconds (600));
            return ScriptedBrain::process (x, n);
        }
        int calls = 0;
    };

    constexpr double rate = 48000.0;
    JamBody body (std::make_unique<Hanging> (rate, 0.5), { rate, 0.0, true });   // with its own thread
    std::vector<float> left (512), right (512), silence (512);
    double slowest = 0.0;
    for (int b = 0; b < 700; ++b)   // 7.5 s of sound, about three times faster than real time
    {
        float* out[] { left.data(), right.data() };
        const auto start = std::chrono::steady_clock::now();
        body.audioBlock (silence.data(), out, 2, 512);
        slowest = std::max (slowest, std::chrono::duration<double> (std::chrono::steady_clock::now() - start).count());
        std::this_thread::sleep_for (std::chrono::milliseconds (3));
    }
    CHECK (slowest < 0.3);   // generous for a busy CI machine, but far below the hang
    CHECK (body.getStatus().beatsPlayed >= 11);
}
