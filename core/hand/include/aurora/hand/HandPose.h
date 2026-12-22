// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace aurora::hand
{
struct Point
{
    float x = 0.0f, y = 0.0f;
    Point operator+ (Point o) const { return { x + o.x, y + o.y }; }
    Point operator- (Point o) const { return { x - o.x, y - o.y }; }
    Point operator* (float k) const { return { x * k, y * k }; }
    float length() const { return std::hypot (x, y); }
};

/** One look at the user's hand: 21 points in the usual order (0 wrist, 1-4
    thumb, 5-8 index, 9-12 middle, 13-16 ring, 17-20 little finger, base to tip).

    Units are picture heights: y runs 0..1 down, x runs 0..aspect. The picture is
    already mirrored, so moving the hand to the right moves it right. */
struct HandPose
{
    static constexpr std::size_t numPoints = 21;
    std::array<Point, numPoints> points {};
    bool visible = false;
    double time = 0.0;                  ///< seconds, any origin
    float aspect = 4.0f / 3.0f;         ///< picture width / height

    /** Wrist to the base of the middle finger: does not change when fingers bend. */
    float size() const { return (points[9] - points[0]).length(); }

    /** Where the hand points at: in front of the palm, about where thumb and
        index finger meet. Made only from points that stay put when the fingers
        bend, so closing the hand does not move it. */
    Point pointer() const { return points[0] + ((points[5] + points[9]) * 0.5f - points[0]) * 1.55f; }

    bool isValid() const
    {
        for (const auto& p : points)
            if (! std::isfinite (p.x) || ! std::isfinite (p.y))
                return false;
        return std::isfinite (time) && std::isfinite (aspect) && aspect > 0.1f && size() > 0.01f;
    }
};
} // namespace aurora::hand
