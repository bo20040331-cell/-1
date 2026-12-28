// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/hand/HandGestures.h"

namespace aurora::hand
{
enum class SampleShape { open, pinch, fist };

/** A made-up right hand for tests and the smoke test (no camera): when it is first
    seen its pointer is at (x, y) across the window. */
inline HandPose samplePose (SampleShape shape, float x, float y, double time, float size = 0.2f)
{
    // Wrist at the origin, middle finger base at (0, -1).
    static constexpr std::array<Point, 21> open { {
        { 0, 0 }, { -0.38f, -0.18f }, { -0.68f, -0.48f }, { -0.92f, -0.74f }, { -1.12f, -0.98f },
        { -0.34f, -0.98f }, { -0.44f, -1.42f }, { -0.49f, -1.70f }, { -0.53f, -1.95f },
        { 0, -1 }, { 0, -1.50f }, { 0, -1.82f }, { 0, -2.10f },
        { 0.30f, -0.93f }, { 0.38f, -1.38f }, { 0.43f, -1.67f }, { 0.47f, -1.92f },
        { 0.55f, -0.78f }, { 0.72f, -1.10f }, { 0.82f, -1.31f }, { 0.91f, -1.50f } } };
    static constexpr std::array<Point, 21> pinch { {
        { 0, 0 }, { -0.36f, -0.22f }, { -0.60f, -0.58f }, { -0.66f, -0.96f }, { -0.60f, -1.30f },
        { -0.34f, -0.98f }, { -0.62f, -1.36f }, { -0.72f, -1.44f }, { -0.66f, -1.38f },
        { 0, -1 }, { -0.04f, -1.48f }, { -0.06f, -1.76f }, { -0.08f, -1.98f },
        { 0.30f, -0.93f }, { 0.36f, -1.38f }, { 0.40f, -1.66f }, { 0.43f, -1.88f },
        { 0.55f, -0.78f }, { 0.72f, -1.10f }, { 0.82f, -1.31f }, { 0.91f, -1.50f } } };
    static constexpr std::array<Point, 21> fist { {
        { 0, 0 }, { -0.36f, -0.24f }, { -0.56f, -0.58f }, { -0.36f, -0.84f }, { -0.06f, -0.88f },
        { -0.34f, -0.98f }, { -0.38f, -1.26f }, { -0.34f, -0.98f }, { -0.30f, -0.78f },
        { 0, -1 }, { 0, -1.32f }, { 0, -1.00f }, { 0, -0.78f },
        { 0.30f, -0.93f }, { 0.32f, -1.22f }, { 0.30f, -0.94f }, { 0.28f, -0.74f },
        { 0.55f, -0.78f }, { 0.58f, -1.04f }, { 0.54f, -0.82f }, { 0.50f, -0.66f } } };

    HandPose p;
    p.points = shape == SampleShape::open ? open : shape == SampleShape::pinch ? pinch : fist;
    p.visible = true;
    p.time = time;
    for (auto& q : p.points)
        q = q * size;
    const auto inside = 1.0f - 2.0f * HandGestures::edge;
    const Point target { (HandGestures::edge + x * inside) * p.aspect, HandGestures::edge + y * inside };
    const auto shift = target - p.pointer();
    for (auto& q : p.points)
        q = q + shift;
    return p;
}
} // namespace aurora::hand
