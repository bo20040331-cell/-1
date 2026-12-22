// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/hand/SamplePoses.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <limits>
#include <vector>

using namespace aurora::hand;
using Event = HandGestures::Event;

namespace
{
struct Player
{
    HandGestures gestures;
    double time = 1.0;
    std::vector<Event> events;
    HandGestures::Output last;

    void show (SampleShape shape, float x, float y, int frames = 1)
    {
        for (int i = 0; i < frames; ++i)
            feed (samplePose (shape, x, y, time));
    }
    void feed (HandPose p)
    {
        p.time = time;
        time += 1.0 / 30.0;
        last = gestures.update (p);
        if (last.event != Event::none)
            events.push_back (last.event);
    }
};
}

TEST_CASE ("Hand: closing and opening is a click that stays on its target", "[hand]")
{
    for (const auto closed : { SampleShape::pinch, SampleShape::fist })
    {
        Player p;
        p.show (SampleShape::open, 0.3f, 0.6f, 10);
        CHECK (p.last.visible);
        CHECK (p.events.empty());
        CHECK (p.last.x == Catch::Approx (0.3).margin (0.003));
        CHECK (p.last.y == Catch::Approx (0.6).margin (0.003));

        p.show (closed, 0.3f, 0.6f, 5);
        CHECK (p.last.down);
        for (int i = 0; i < 10; ++i)   // a trembling hand
            p.show (closed, 0.3f + (i % 2 == 0 ? 0.004f : -0.004f), 0.6f);
        CHECK (p.last.x == Catch::Approx (0.3).margin (0.004));
        p.show (SampleShape::open, 0.33f, 0.6f, 3);
        CHECK (p.events == std::vector { Event::press, Event::release });
    }
}

TEST_CASE ("Hand: a press that moves drags without a jump and follows the hand", "[hand]")
{
    Player p;
    p.show (SampleShape::open, 0.2f, 0.5f, 10);
    p.show (SampleShape::pinch, 0.2f, 0.5f, 4);
    float previous = p.last.x, largest = 0.0f;
    for (int i = 1; i <= 60; ++i)
    {
        p.show (SampleShape::pinch, 0.2f + 0.01f * (float) i, 0.5f);
        largest = std::max (largest, std::abs (p.last.x - previous));
        previous = p.last.x;
    }
    p.show (SampleShape::pinch, 0.8f, 0.5f, 20);
    CHECK (largest < 0.03f);
    CHECK (p.last.x == Catch::Approx (0.8).margin (0.03));
    CHECK (p.last.down);
    CHECK (p.events == std::vector { Event::press });
}

TEST_CASE ("Hand: one odd frame, a lost hand and bad data", "[hand]")
{
    Player p;
    p.show (SampleShape::open, 0.5f, 0.5f, 5);
    p.show (SampleShape::pinch, 0.5f, 0.5f, 1);
    p.show (SampleShape::open, 0.5f, 0.5f, 5);
    CHECK (p.events.empty());

    p.show (SampleShape::pinch, 0.5f, 0.5f, 5);
    HandPose none;
    for (int i = 0; i < 5; ++i)
        p.feed (none);
    CHECK (p.last.down);   // a short gap does not drop what is held
    for (int i = 0; i < 10; ++i)
        p.feed (none);
    CHECK_FALSE (p.last.visible);
    CHECK (p.events == std::vector { Event::press, Event::cancel });

    auto bad = samplePose (SampleShape::open, 0.5f, 0.5f, 0.0);
    bad.points[8].x = std::numeric_limits<float>::quiet_NaN();
    p.feed (bad);
    CHECK_FALSE (p.last.visible);

    p.show (SampleShape::open, 5.0f, -3.0f, 5);   // far outside: stays in the window
    CHECK (p.last.x == 1.0f);
    CHECK (p.last.y == 0.0f);

    const auto before = p.last;
    const auto late = p.gestures.update (samplePose (SampleShape::pinch, 0.1f, 0.1f, 0.5));   // older than the last
    CHECK (late.x == before.x);
    CHECK (late.event == Event::none);
}

TEST_CASE ("Hand: works near and far from the camera", "[hand]")
{
    for (const float size : { 0.07f, 0.2f, 0.45f })
    {
        CHECK (HandGestures::openness (samplePose (SampleShape::open, 0.5f, 0.5f, 0, size)) > HandGestures::openAbove);
        CHECK (HandGestures::openness (samplePose (SampleShape::pinch, 0.5f, 0.5f, 0, size)) < HandGestures::closeBelow);
        CHECK (HandGestures::openness (samplePose (SampleShape::fist, 0.5f, 0.5f, 0, size)) < HandGestures::closeBelow);
    }
}

TEST_CASE ("Hand: leaning towards the camera is not a fist", "[hand]")
{
    // Seen from the front, a leaning open hand is squeezed along its fingers.
    auto p = samplePose (SampleShape::open, 0.5f, 0.5f, 0.0);
    const auto wrist = p.points[0];
    for (std::size_t i = 1; i < p.points.size(); ++i)
    {
        const bool finger = i >= 5;
        const auto base = finger ? p.points[5 + (i - 5) / 4 * 4] : wrist;
        if (finger && (i - 5) % 4 != 0)
            p.points[i] = base + (p.points[i] - base) * 0.3f;
    }
    CHECK (HandGestures::openness (p) > HandGestures::openAbove);
}
