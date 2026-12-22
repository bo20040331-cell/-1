// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/hand/SamplePoses.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

using namespace aurora::hand;
using Event = HandGestures::Event;

namespace
{
/** Shows a hand to the gestures, some pictures a second. */
struct Player
{
    HandGestures gestures;
    double time = 1.0, pictures = 30.0;
    Point at { 0.5f, 0.5f };            ///< in the picture, as samplePose takes it
    std::vector<Event> events;
    HandGestures::Output last;

    void feed (HandPose p)
    {
        p.time = time;
        time += 1.0 / pictures;
        last = gestures.update (p);
        if (last.event != Event::none)
            events.push_back (last.event);
    }
    void show (SampleShape shape, int frames = 1)
    {
        for (int i = 0; i < frames; ++i)
            feed (samplePose (shape, at.x, at.y, time));
    }
    void move (SampleShape shape, float dx, float dy, double seconds)
    {
        const auto n = std::max (1, (int) (seconds * pictures));
        for (int i = 0; i < n; ++i)
        {
            at = at + Point { dx / (float) n, dy / (float) n };
            show (shape);
        }
    }
    /** Moves the hand until the pointer is there, as a person does. */
    void aim (float x, float y, SampleShape shape = SampleShape::open)
    {
        for (int i = 0; i < 240 && (i < 3 || std::hypot (last.x - x, last.y - y) > 0.004f); ++i)
        {
            show (shape);
            at = at + Point { (x - last.x) * 0.2f, (y - last.y) * 0.2f };
        }
    }
};
}

TEST_CASE ("Hand: closing and opening is a click that stays on its target", "[hand]")
{
    for (const auto pictures : { 30.0, 15.0, 8.0 })
        for (const auto closed : { SampleShape::pinch, SampleShape::fist })
            for (const float slide : { 0.0f, 0.012f, 0.03f })
            {
                Player p;
                p.pictures = pictures;
                p.show (SampleShape::open, 5);
                p.aim (0.3f, 0.6f);
                CHECK (p.last.visible);
                CHECK (p.events.empty());
                CHECK (p.last.x == Catch::Approx (0.3).margin (0.02));

                const auto x = p.last.x;
                p.move (closed, slide, slide, 0.3);      // the hand slips while the fingers close
                CHECK (p.last.down);
                CHECK (p.last.x == Catch::Approx (x).margin (0.03));
                p.show (SampleShape::open, 6);
                CHECK (p.events == std::vector { Event::press, Event::release });
            }
}

TEST_CASE ("Hand: a press that moves drags without a jump and follows the hand", "[hand]")
{
    Player p;
    p.show (SampleShape::open, 5);
    p.aim (0.2f, 0.5f);
    p.show (SampleShape::pinch, 14);
    const auto start = p.last.x;
    float previous = start, largest = 0.0f;
    for (int i = 0; i < 60; ++i)
    {
        p.move (SampleShape::pinch, 0.01f, 0.0f, 0.03);
        largest = std::max (largest, std::abs (p.last.x - previous));
        previous = p.last.x;
    }
    CHECK (largest < 0.04f);
    CHECK (p.last.x > start + 0.3f);
    CHECK (p.last.down);
    CHECK (p.events == std::vector { Event::press });
}

TEST_CASE ("Hand: a slow hand is precise, a quick one gets further", "[hand]")
{
    const auto travel = [] (double seconds)
    {
        Player p;
        p.show (SampleShape::open, 10);
        const auto from = p.last.x;
        p.move (SampleShape::open, 0.15f, 0.0f, seconds);
        p.show (SampleShape::open, 20);
        return p.last.x - from;
    };
    const auto slow = travel (2.0), quick = travel (0.2);
    CHECK (slow > 0.08f);
    CHECK (quick > slow * 1.1f);
    CHECK (quick < 0.35f);
}

TEST_CASE ("Hand: it goes over the edge step by step and comes back, never stuck half way", "[hand]")
{
    for (const Point way : { Point { 1, 0 }, Point { -1, 0 }, Point { 0, 1 }, Point { 0, -1 } })
    {
        Player p;
        p.show (SampleShape::open, 10);
        const auto along = [&] (Point q) { return way.x * (q.x - 0.5f) + way.y * (q.y - 0.5f) + 0.5f; };
        auto previous = along (p.gestures.place (p.time, 1.0 / 60.0));
        float jump = 0.0f, furthest = previous;
        const auto look = [&]
        {
            const auto now = along (p.gestures.place (p.time, 1.0 / 30.0));
            jump = std::max (jump, std::abs (now - previous));
            previous = now;
            furthest = std::max (furthest, now);
        };
        for (int i = 0; i < 30; ++i)   // out to the border of the picture
        {
            p.move (SampleShape::open, way.x * 0.024f, way.y * 0.024f, 0.03);
            look();
        }
        HandPose none;
        for (int i = 0; i < 20; ++i)   // and out of sight
        {
            p.feed (none);
            look();
        }
        CHECK (p.last.leaving);
        CHECK (furthest > 1.35f);
        CHECK (jump < 0.12f);
        CHECK_FALSE (p.last.isInside());

        for (int i = 0; i < 40; ++i)   // back in from the same side
        {
            p.move (SampleShape::open, -way.x * 0.02f, -way.y * 0.02f, 0.03);
            look();
        }
        CHECK (jump < 0.15f);
        CHECK (previous < 1.0f);
    }
}

TEST_CASE ("Hand: shown between two pictures without swinging past", "[hand]")
{
    for (const auto pictures : { 30.0, 15.0 })
    {
        HandGestures g;
        double now = 1.0, nextPicture = 1.0;
        const auto place = [] (double t) { return 0.3f + 0.4f * (float) std::clamp ((t - 2.0) / 0.4, 0.0, 1.0); };
        std::vector<float> seen;
        for (; now < 4.0; now += 1.0 / 60.0)
        {
            if (now >= nextPicture)
            {
                nextPicture += 1.0 / pictures;
                g.update (samplePose (SampleShape::open, place (now), 0.5f, now));
            }
            seen.push_back (g.place (now, 1.0 / 60.0).x);
        }
        const auto end = seen.back(), start = seen[50];
        CHECK (end > start + 0.2f);
        CHECK (*std::max_element (seen.begin(), seen.end()) < end + 0.16f * (end - start));
        const auto [low, high] = std::minmax_element (seen.end() - 40, seen.end());
        CHECK (*high - *low < 0.002f);
    }
}

TEST_CASE ("Hand: one odd frame, a lost hand and bad data", "[hand]")
{
    Player p;
    p.show (SampleShape::open, 5);
    p.show (SampleShape::pinch, 1);
    p.show (SampleShape::open, 5);
    CHECK (p.events.empty());

    p.show (SampleShape::pinch, 5);
    p.show (SampleShape::open, 1);
    p.show (SampleShape::pinch, 5);
    CHECK (p.last.down);               // one odd frame does not drop it either
    HandPose none;
    for (int i = 0; i < 10; ++i)
        p.feed (none);
    CHECK (p.last.down);               // nor does a short gap
    for (int i = 0; i < 20; ++i)
        p.feed (none);
    CHECK_FALSE (p.last.visible);
    CHECK (p.events == std::vector { Event::press, Event::cancel });

    auto bad = samplePose (SampleShape::open, 0.5f, 0.5f, 0.0);
    bad.points[8].x = std::numeric_limits<float>::quiet_NaN();
    p.feed (bad);
    CHECK_FALSE (p.last.visible);

    p.at = { 5.0f, -3.0f };
    p.show (SampleShape::open, 5);     // far outside: a limit all the same
    CHECK (p.last.x == 1.0f + HandGestures::beyond);
    CHECK (p.last.y == -HandGestures::beyond);

    const auto before = p.last;
    const auto late = p.gestures.update (samplePose (SampleShape::pinch, 0.1f, 0.1f, 0.5));   // older than the last
    CHECK (late.x == before.x);
    CHECK (late.event == Event::none);
}

TEST_CASE ("Hand: a fist that comes into view presses nothing", "[hand]")
{
    Player p;
    p.show (SampleShape::fist, 20);
    CHECK (p.last.visible);
    CHECK (p.events.empty());
    p.show (SampleShape::open, 5);
    p.show (SampleShape::fist, 5);
    CHECK (p.events == std::vector { Event::press });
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
    for (std::size_t i = 5; i < p.points.size(); ++i)
        if (const auto base = p.points[5 + (i - 5) / 4 * 4]; (i - 5) % 4 != 0)
            p.points[i] = base + (p.points[i] - base) * 0.3f;
    CHECK (HandGestures::openness (p) > HandGestures::openAbove);
}
