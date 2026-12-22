// SPDX-License-Identifier: AGPL-3.0-only
// The acceptance list for a body that drums to a brain, checked on the sound itself.
#include "aurora/body/Drummer.h"

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <limits>
#include <new>
#include <vector>

using namespace aurora::body;

namespace
{
thread_local bool countAllocations = false;
thread_local int allocations = 0;
}

void* operator new (std::size_t size)
{
    if (countAllocations)
        ++allocations;
    if (auto* p = std::malloc (size > 0 ? size : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }

namespace
{
/** Plays the drummer like a sound card does, with a brain on the other side. */
struct Stage
{
    Drummer drummer;
    double rate = 48000.0;
    std::size_t buffer = 256;
    std::uint64_t position = 0;
    std::vector<float> audio;   ///< everything rendered so far
    std::function<void (double seconds)> brain;

    double seconds() const { return static_cast<double> (position) / rate; }

    void play (double length)
    {
        std::vector<float> block (buffer);
        const auto end = position + static_cast<std::uint64_t> (length * rate);
        while (position < end)
        {
            if (brain)
                brain (seconds());
            std::fill (block.begin(), block.end(), 0.0f);
            drummer.render (block.data(), buffer, position, rate);
            audio.insert (audio.end(), block.begin(), block.end());
            position += buffer;
        }
    }
};

/** Hears the music's beats and reports each one a while after it happened. */
struct Brain
{
    Drummer& drummer;
    double rate = 48000.0, bpm = 120.0, delay = 0.02, firstBeat = 0.5;
    double silentFrom = 1.0e9, silentUntil = 1.0e9;
    int copies = 1;
    std::uint64_t sent = 0;

    void operator() (double now)
    {
        for (;;)
        {
            const auto at = firstBeat + static_cast<double> (sent) * 60.0 / bpm;
            if (at + delay > now)
                return;
            ++sent;
            if (now < silentFrom || now >= silentUntil)
                for (int i = 0; i < copies; ++i)
                    drummer.beatReceived (beat (at));
        }
    }
    Beat beat (double at) const
    {
        return { sent, static_cast<std::uint64_t> (std::llround (at * rate)), bpm, 0.9f, static_cast<std::uint8_t> ((sent - 1) % 4 + 1), 4 };
    }
};

/** When each drum hit starts. Hits are at least an eighth note apart and every
    hit begins much louder than the tail before it. */
std::vector<double> hits (const std::vector<float>& audio, double rate, double bpm)
{
    // A hit restarts its hi-hat, whose noise is far steeper than any tail.
    std::vector<double> result;
    const auto gap = static_cast<std::size_t> (0.85 * 0.5 * 60.0 / bpm * rate);
    for (std::size_t i = 1; i < audio.size(); ++i)
    {
        if (std::abs (audio[i] - audio[i - 1]) > 0.035f)
        {
            result.push_back (static_cast<double> (i) / rate);
            i += gap;
        }
    }
    return result;
}

/** The largest distance from the grid of eighth notes, in milliseconds. */
double worstError (const std::vector<double>& times, double bpm, double firstBeat, double from = 0.0, double to = 1.0e9)
{
    const auto eighth = 30.0 / bpm;
    double worst = 0.0;
    for (const auto t : times)
        if (t >= from && t < to)
        {
            const auto steps = (t - firstBeat) / eighth;
            worst = std::max (worst, std::abs (steps - std::round (steps)) * eighth * 1000.0);
        }
    return worst;
}

double longestGap (const std::vector<double>& t)
{
    double longest = 0.0;
    for (std::size_t i = 1; i < t.size(); ++i)
        longest = std::max (longest, t[i] - t[i - 1]);
    return longest;
}
double shortestGap (const std::vector<double>& t)
{
    double shortest = 1.0e9;
    for (std::size_t i = 1; i < t.size(); ++i)
        shortest = std::min (shortest, t[i] - t[i - 1]);
    return shortest;
}

std::vector<double> drumWithBrain (Stage& stage, Brain& brain, double length)
{
    stage.brain = [&brain] (double now) { brain (now); };
    stage.drummer.setSource (Drummer::Source::externalBrain);
    stage.drummer.setEnabled (true);
    stage.play (length);
    return hits (stage.audio, stage.rate, brain.bpm);
}
}

TEST_CASE ("the drums stay within 5 ms of the brain's beat", "[body][drums]")
{
    for (const double bpm : { 60.0, 120.0, 180.0 })
    {
        Stage stage;
        Brain brain { stage.drummer };
        brain.bpm = bpm;
        const auto times = drumWithBrain (stage, brain, 60.0);
        INFO (bpm << " bpm");
        CHECK (times.size() > static_cast<std::size_t> (2.0 * bpm - 6.0));
        CHECK (times.size() <= static_cast<std::size_t> (2.0 * bpm));
        CHECK (worstError (times, bpm, brain.firstBeat) < 5.0);
    }
}

TEST_CASE ("buffer size and sample rate make no difference to the drums", "[body][drums]")
{
    std::vector<double> reference;
    for (const double rate : { 44100.0, 48000.0, 96000.0 })
        for (const std::size_t buffer : { 32u, 64u, 128u, 480u, 1024u, 2048u })
        {
            Stage stage;
            stage.rate = rate;
            stage.buffer = buffer;
            Brain brain { stage.drummer };
            brain.rate = rate;
            brain.delay = 0.1;
            auto times = drumWithBrain (stage, brain, 12.0);
            INFO (rate << " Hz, " << buffer << " samples");
            times.erase (times.begin(), std::find_if (times.begin(), times.end(), [] (double t) { return t > 1.4; }));
            times.erase (std::find_if (times.begin(), times.end(), [] (double t) { return t > 11.9; }), times.end());
            if (reference.empty())
                reference = times;
            REQUIRE (times.size() == reference.size());
            for (std::size_t i = 0; i < times.size(); ++i)
                REQUIRE (std::abs (times[i] - reference[i]) < 0.001);
        }
}

TEST_CASE ("a brain that is 100 or 300 ms slow does not make the drums late", "[body][drums]")
{
    for (const double delay : { 0.1, 0.3 })
    {
        Stage stage;
        Brain brain { stage.drummer };
        brain.delay = delay;
        const auto times = drumWithBrain (stage, brain, 30.0);
        INFO (delay);
        CHECK (worstError (times, 120.0, brain.firstBeat) < 5.0);
        CHECK (longestGap (times) < 0.255);
        CHECK (shortestGap (times) > 0.245);
    }
}

TEST_CASE ("the drums come out early by the sound card's latency", "[body][drums]")
{
    Stage stage;
    stage.drummer.setLatency (0.03 * stage.rate);
    Brain brain { stage.drummer };
    const auto times = drumWithBrain (stage, brain, 10.0);
    CHECK (worstError (times, 120.0, brain.firstBeat - 0.03) < 1.0);
}

TEST_CASE ("an unsteady brain does not make the drums unsteady", "[body][drums]")
{
    Stage stage;
    Brain exact { stage.drummer };
    std::uint64_t sent = 0;
    stage.brain = [&] (double now)
    {
        const auto at = 0.5 + 0.5 * static_cast<double> (sent);
        if (at + 0.05 > now)
            return;
        ++sent;
        exact.sent = sent;
        auto b = exact.beat (at + (sent % 3 == 0 ? 0.01 : sent % 3 == 1 ? -0.01 : 0.0));
        b.bpm = 120.0 + (sent % 2 == 0 ? 1.0 : -1.0);
        stage.drummer.beatReceived (b);
    };
    stage.drummer.setSource (Drummer::Source::externalBrain);
    stage.drummer.setEnabled (true);
    stage.play (40.0);
    const auto times = hits (stage.audio, stage.rate, 120.0);
    CHECK (worstError (times, 120.0, 0.5, 5.0) < 8.0);   // less than the 10 ms the brain itself is off
    CHECK (longestGap (times) < 0.26);
}

TEST_CASE ("the drums carry on without the brain and find it again within two bars", "[body][drums]")
{
    Stage stage;
    Brain brain { stage.drummer };
    auto times = drumWithBrain (stage, brain, 10.0);

    stage.brain = {};   // connected, but says nothing for five seconds
    stage.play (5.0);
    times = hits (stage.audio, stage.rate, 120.0);
    CHECK (worstError (times, 120.0, brain.firstBeat) < 5.0);
    CHECK (longestGap (times) < 0.255);

    // It comes back 30 ms away and 2 % faster.
    Brain back { stage.drummer };
    back.bpm = 122.4;
    back.firstBeat = 15.03;
    back.sent = 0;
    stage.brain = [&] (double now)
    {
        const auto at = back.firstBeat + static_cast<double> (back.sent) * 60.0 / back.bpm;
        if (at + 0.05 > now)
            return;
        ++back.sent;
        auto b = back.beat (at);
        b.sequence += 1000;
        stage.drummer.beatReceived (b);
    };
    stage.play (15.0);
    times = hits (stage.audio, stage.rate, 120.0);
    const auto twoBars = 8.0 * 60.0 / back.bpm;
    CHECK (worstError (times, back.bpm, back.firstBeat, 15.03 + twoBars) < 5.0);
    CHECK (longestGap (times) < 0.28);
    CHECK (shortestGap (times) > 0.22);
}

TEST_CASE ("old, repeated and broken beats change nothing", "[body][drums]")
{
    Stage clean, dirty;
    Brain cleanBrain { clean.drummer }, dirtyBrain { dirty.drummer };
    dirtyBrain.copies = 2;
    (void) drumWithBrain (clean, cleanBrain, 5.0);
    (void) drumWithBrain (dirty, dirtyBrain, 5.0);

    int wrong = 0;
    dirty.brain = [&] (double now)
    {
        dirtyBrain (now);
        auto b = dirtyBrain.beat (now);
        const auto nan = std::numeric_limits<double>::quiet_NaN();
        b.sequence += 5000;
        auto bad = b;
        switch (wrong++ % 7)
        {
            case 0: bad.bpm = nan; break;
            case 1: bad.confidence = 7.0f; break;
            case 2: bad.beatInBar = 9; break;
            case 3: bad.bpm = 1000.0; break;
            case 4: bad = dirtyBrain.beat (now - 3.0); bad.sequence += 5000; break;   // three seconds old
            case 5: bad.confidence = 0.1f; break;
            case 6: bad.inputSample = std::numeric_limits<std::uint64_t>::max(); break;
        }
        dirty.drummer.beatReceived (bad);
    };
    clean.play (10.0);
    dirty.play (10.0);

    CHECK (dirty.audio == clean.audio);
    CHECK (clean.drummer.droppedBeatCount() == 0);
    CHECK (dirty.drummer.droppedBeatCount() >= static_cast<std::uint64_t> (wrong));
    CHECK (dirty.drummer.getSource() == Drummer::Source::externalBrain);
}

TEST_CASE ("when the brain fails the fake one takes over without a gap", "[body][drums]")
{
    Stage stage;
    Brain brain { stage.drummer };
    brain.bpm = 100.0;
    (void) drumWithBrain (stage, brain, 10.1);

    SECTION ("it goes away") { stage.drummer.brainDisconnected(); }
    SECTION ("it sends nonsense")
    {
        auto bad = brain.beat (10.0);
        bad.bpm = -1.0;
        for (int i = 0; i < 8; ++i)
            stage.drummer.beatReceived (bad);
    }
    CHECK (stage.drummer.getSource() == Drummer::Source::fakeBrain);
    CHECK (stage.drummer.failoverCount() == 1);

    stage.play (10.0);   // the brain talks on, but is not listened to until the user says so
    CHECK (stage.drummer.getSource() == Drummer::Source::fakeBrain);
    stage.drummer.setSource (Drummer::Source::externalBrain);
    stage.play (10.0);

    const auto times = hits (stage.audio, stage.rate, 100.0);
    CHECK (worstError (times, 100.0, brain.firstBeat) < 5.0);
    CHECK (longestGap (times) < 0.305);
    CHECK (shortestGap (times) > 0.295);
}

TEST_CASE ("unplugging the sound card keeps the tempo", "[body][drums]")
{
    Stage stage;
    stage.drummer.setStartBpm (110.0);
    stage.drummer.setEnabled (true);
    stage.play (5.0);

    stage.drummer.deviceRestarted();
    stage.rate = 44100.0;
    stage.audio.clear();
    stage.play (10.0);

    const auto times = hits (stage.audio, stage.rate, 110.0);
    REQUIRE (times.size() > 30);
    CHECK (worstError (times, 110.0, times.front()) < 1.0);
    CHECK (longestGap (times) < 30.0 / 110.0 + 0.003);
    CHECK (std::abs (stage.drummer.getCurrentBpm() - 110.0) < 0.01);
}

TEST_CASE ("an external brain is found again after the sound card restarts", "[body][drums]")
{
    Stage stage;
    Brain brain { stage.drummer };
    (void) drumWithBrain (stage, brain, 6.0);
    stage.drummer.deviceRestarted();   // same rate: the positions simply go on
    stage.play (10.0);
    const auto times = hits (stage.audio, stage.rate, 120.0);
    CHECK (worstError (times, 120.0, brain.firstBeat) < 5.0);
    CHECK (longestGap (times) < 0.255);
}

TEST_CASE ("half an hour of drumming is clean and allocates nothing", "[body][drums]")
{
    Drummer drummer;
    drummer.setSource (Drummer::Source::externalBrain);
    drummer.setEnabled (true);
    Brain brain { drummer, 44100.0 };

    std::vector<float> block (512);
    float peak = 0.0f, step = 0.0f, last = 0.0f;
    bool finite = true;
    allocations = 0;
    countAllocations = true;
    for (std::uint64_t position = 0; position < 1800u * 44100u; position += block.size())
    {
        brain (static_cast<double> (position) / 44100.0);
        std::fill (block.begin(), block.end(), 0.0f);
        drummer.render (block.data(), block.size(), position, 44100.0);
        for (const auto x : block)
        {
            finite = finite && std::isfinite (x);
            peak = std::max (peak, std::abs (x));
            step = std::max (step, std::abs (x - last));
            last = x;
        }
    }
    countAllocations = false;

    CHECK (allocations == 0);
    CHECK (finite);
    CHECK (peak > 0.2f);
    CHECK (peak < 0.95f);
    CHECK (step < 0.7f);
    CHECK (std::abs (drummer.getCurrentBpm() - 120.0) < 0.01);
}

TEST_CASE ("switched off, the drummer leaves the sound exactly as it was", "[body][drums]")
{
    Drummer drummer;
    std::vector<float> audio (4800);
    for (std::size_t i = 0; i < audio.size(); ++i)
        audio[i] = std::sin (static_cast<float> (i) * 0.01f);
    const auto before = audio;

    drummer.beatReceived ({ 1, 100, 120.0, 1.0f, 1, 4 });
    drummer.render (audio.data(), audio.size(), 0, 48000.0);
    CHECK (audio == before);

    // Off again: what is sounding rings out, then nothing.
    drummer.setEnabled (true);
    for (std::uint64_t p = 0; p < 96000; p += audio.size())
        drummer.render (audio.data(), audio.size(), p, 48000.0);
    drummer.setEnabled (false);
    for (std::uint64_t p = 96000; p < 144000; p += audio.size())
        drummer.render (audio.data(), audio.size(), p, 48000.0);
    audio = before;
    drummer.render (audio.data(), audio.size(), 144000, 48000.0);
    CHECK (audio == before);
    CHECK (drummer.getCurrentBpm() == 0.0);
}
