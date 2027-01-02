// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/jam/JamTape.h"
#include "aurora/jam/LightInstrument.h"
#include "aurora/jam/StudioSound.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

using namespace aurora::jam;

namespace
{
constexpr int rate = 48000;

StudioPart partOf (const TakePart& p)
{
    if (p.who == TakePart::Who::guest)    return StudioPart::strings;
    if (p.who == TakePart::Who::yourHand) return (StudioPart) ((int) StudioPart::human + p.index);
    return (StudioPart) p.index;
}

/** The take, played from tracks. */
std::vector<float> replay (const Take& take, std::size_t length)
{
    std::vector<float> out (length, 0.0f);
    const auto sixteenth = 15.0 / (take.bpm > 0.0 ? take.bpm : 92.0);
    for (const auto& part : take.parts)
    {
        auto sound = std::make_unique<StudioSound>();
        sound->prepare (partOf (part), rate);
        std::multimap<std::pair<long, int>, TakePart::Note> events;     // a note ends before the next begins
        for (const auto& n : part.notes)
        {
            events.insert ({ { std::lround ((n.start + n.length) * rate), 0 }, n });
            events.insert ({ { std::lround (n.start * rate), 1 }, n });
        }
        std::vector<float> own (length, 0.0f);
        std::size_t at = 0;
        for (const auto& [when, n] : events)
        {
            const auto to = std::clamp ((std::size_t) when.first, at, length);
            sound->render (own.data() + at, to - at);
            at = to;
            if (when.second == 1) sound->noteOn (n.pitch, n.velocity, sixteenth, (int) std::lround (n.start / sixteenth) % 16);
            else                  sound->noteOff (n.pitch);
        }
        sound->render (own.data() + at, length - at);
        if (part.who == TakePart::Who::yourHand)    // what the delay effect of its track does (tracktion::DelayPlugin)
        {
            const auto echo = studioEcho();
            const auto wet = std::sin (echo.mix * 1.5707963f), dry = std::cos (echo.mix * 1.5707963f), back = std::pow (10.0f, echo.feedbackDb / 20.0f);
            std::vector<float> line ((std::size_t) (echo.milliseconds * rate / 1000.0f), 0.0f);
            for (std::size_t i = 0; i < length; ++i)
            {
                auto& b = line[i % line.size()];
                const auto in = own[i];
                own[i] = dry * in + wet * b;
                b = in + back * b;
            }
        }
        for (std::size_t i = 0; i < length; ++i)
            out[i] += own[i];
    }
    return out;
}

/** Loudness every 50 ms, in three bands (below 200 Hz, below 2 kHz, above). */
std::vector<double> shape (const std::vector<float>& a, std::size_t from, std::size_t length)
{
    std::vector<double> all;
    float low = 0.0f, mid = 0.0f;
    std::array<double, 3> sums {};
    for (std::size_t i = 0; i < length; ++i)
    {
        const auto v = a[from + i];
        low += (v - low) * 0.026f;
        mid += (v - mid) * 0.23f;
        sums[0] += low * low; sums[1] += (mid - low) * (mid - low); sums[2] += (v - mid) * (v - mid);
        if (i % 2400 == 2399)
        {
            for (auto& s : sums) { all.push_back (std::sqrt (s / 2400.0)); s = 0.0; }
        }
    }
    return all;
}
}

TEST_CASE ("Studio sound: velocities keep loudness and tell solo notes apart", "[jam][studio]")
{
    for (const auto level : { 0.03f, 0.1f, 0.44f, 0.76f, 1.0f })
        for (const bool solo : { false, true })
        {
            const auto v = velocityOf (level, solo);
            CHECK ((v % 2 != 0) == solo);
            CHECK (std::abs (levelOf (v) / level - 1.0f) < 0.09f);
        }
    CHECK (velocityOf (0.0f, false) == 2);
    CHECK (velocityOf (0.0f, true) == 1);
    CHECK (velocityOf (std::nanf (""), true) == 1);
}

TEST_CASE ("Studio sound: a take played from tracks sounds as it did in the studio", "[jam][studio]")
{
    const bool withHands = GENERATE (false, true);
    INFO ("hands: " << withHands);
    auto studio = std::make_unique<LightInstrument>();
    JamTape tape;
    std::vector<float> live;
    const auto run = [&] (double seconds)
    {
        for (int left = (int) (seconds * rate); left > 0; left -= 480)
        {
            live.resize (live.size() + 480, 0.0f);
            studio->render (live.data() + live.size() - 480, 480);
            tape.collect (studio->getTapeFeed());
        }
    };
    studio->prepare (rate);
    studio->setOpen (true);
    studio->stopBand();
    run (0.1);
    tape.start (studio->getClock());
    studio->startBand();
    studio->getGuest().setInvited (true);
    if (withHands)
    {
        run (2.6);
        for (const int note : { 60, 64, 67, 65 }) { studio->sing (0, { (float) note, note }, 0.5f, 0.6f); run (0.4); }
        studio->sing (0, { 65.0f, 65 }, 0.5f, 0.0f);
        run (0.5);
    }
    Phrase his;
    his.guest = 1;
    his.add ({ 72, 0, 4 }); his.add ({ 76, 4, 4 }); his.add ({ 79, 8, 6 });
    REQUIRE (studio->getGuest().answer (his));
    run (12.0);
    const auto take = tape.stop (studio->getClock());
    REQUIRE (take.parts.size() == (withHands ? 6u : 5u));

    const auto again = replay (take, live.size());
    // Where the take begins in what was heard: the first kick, 0.03 s after the players were called.
    const auto begin = (std::size_t) (0.1 * rate) + (std::size_t) (0.03 * rate);
    const auto length = std::min (live.size() - begin, (std::size_t) (12.0 * rate));
    const auto a = shape (live, begin, length), b = shape (again, 0, length);
    double ab = 0.0, aa = 0.0, bb = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) { ab += a[i] * b[i]; aa += a[i] * a[i]; bb += b[i] * b[i]; }
    CAPTURE (ab / std::sqrt (aa * bb), std::sqrt (bb / aa));
    CHECK (ab / std::sqrt (aa * bb) > 0.97);
    CHECK (std::abs (20.0 * std::log10 (std::sqrt (bb / aa))) < 1.0);
}

TEST_CASE ("Studio sound: it ends, is never too loud, and nonsense does nothing", "[jam][studio]")
{
    for (int p = 0; p < numStudioParts; ++p)
    {
        INFO (p);
        auto s = std::make_unique<StudioSound>();
        s->prepare ((StudioPart) p, 0.0);
        std::vector<float> out (rate * 3, 0.0f);
        s->noteOff (60);
        for (int n = -5; n < 140; n += 3) s->noteOn (n, n, n, n);
        s->render (out.data(), 100);
        for (int n = 0; n < 128; ++n) s->noteOff (n);
        s->silence();
        out.assign (out.size(), 0.0f);
        s->render (out.data(), out.size());
        CHECK (std::all_of (out.begin(), out.end(), [] (float v) { return std::isfinite (v) && std::abs (v) < 8.0f; }));
        CHECK (std::all_of (out.end() - 4800, out.end(), [] (float v) { return std::abs (v) < 0.003f; }));
        // A held note goes on as long as it is held, but for the ones that fade like a string.
        if (p == (int) StudioPart::guitar)
        {
            s->noteOn (60, 101, 0.16, 0);
            out.assign (out.size(), 0.0f);
            s->render (out.data(), out.size());
            const auto loud = [] (float v) { return std::abs (v) > 0.02f; };
            CHECK (std::any_of (out.begin() + rate / 2, out.begin() + rate / 2 + 4800, loud));
            CHECK (std::none_of (out.end() - 4800, out.end(), loud));
        }
        else if (p >= (int) StudioPart::strings)
        {
            s->noteOn (60, 101, 0.16, 0);
            out.assign (out.size(), 0.0f);
            s->render (out.data(), out.size());
            CHECK (std::any_of (out.end() - 4800, out.end(), [] (float v) { return std::abs (v) > 0.02f; }));
        }
    }
}
