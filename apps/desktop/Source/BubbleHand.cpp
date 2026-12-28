// SPDX-License-Identifier: AGPL-3.0-only
#include "BubbleHand.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace aurora::desktop
{
namespace
{
    constexpr float shownSize = 92.0f;     // wrist to middle finger base, in pixels
    constexpr float pictureScale = 0.5f;   // drawn smaller and enlarged: soft anyway, and quick

    struct Capsule { hand::Point a, b; float ra, rb; };

    float distanceTo (const Capsule& c, float x, float y)
    {
        const auto dx = c.b.x - c.a.x, dy = c.b.y - c.a.y;
        const auto t = juce::jlimit (0.0f, 1.0f, ((x - c.a.x) * dx + (y - c.a.y) * dy) / juce::jmax (1.0e-4f, dx * dx + dy * dy));
        return std::hypot (x - c.a.x - dx * t, y - c.a.y - dy * t) - (c.ra + (c.rb - c.ra) * t);
    }

    float smoothMin (float a, float b, float k)
    {
        const auto h = juce::jmax (k - std::abs (a - b), 0.0f) / k;
        return juce::jmin (a, b) - h * h * k * 0.25f;
    }

    /** Colours of a thin film, going round as it gets thicker. */
    std::array<float, 3> film (float thickness)
    {
        const auto wave = [thickness] (float shift) { return 0.5f + 0.5f * std::cos (juce::MathConstants<float>::twoPi * (thickness + shift)); };
        return { 0.45f + 0.55f * wave (0.0f), 0.42f + 0.52f * wave (0.36f), 0.55f + 0.45f * wave (0.68f) };
    }
}

BubbleHand::BubbleHand()
{
    setInterceptsMouseClicks (false, false);
    setWantsKeyboardFocus (false);
}

juce::Image BubbleHand::render (const hand::HandPose& pose, float size, juce::Point<float> body, juce::Point<float>& origin)
{
    const auto k = size / juce::jmax (0.01f, pose.size());
    const auto palmPoint = pose.pointer();
    std::array<hand::Point, hand::HandPose::numPoints> p;
    for (std::size_t i = 0; i < p.size(); ++i)
    {
        p[i] = (pose.points[i] - palmPoint) * k;
        // Finger tips are further from the eyes than the wrist. And a hand never reaches
        // further than this: a wild point must not make a giant picture.
        const auto far = 1.0f / (1.0f - 0.1f * juce::jlimit (-2.6f, 1.2f, p[i].y / size));
        p[i] = p[i] * juce::jmin (far, size * 2.0f / juce::jmax (1.0f, p[i].length()));
    }

    // The arm: the way the hand comes from, and a little towards the user.
    const auto unit = [] (hand::Point v) { return v * (1.0f / juce::jmax (0.001f, v.length())); };
    const auto way = unit (unit (p[0] - p[9]) * 0.9f + unit ({ body.x, body.y }) * 0.3f);
    auto elbow = p[0] + way * (size * 2.7f), armEnd = p[0] + way * (size * 1.75f);

    auto minX = armEnd.x, minY = armEnd.y, maxX = minX, maxY = minY;
    const auto margin = size * 0.62f;
    for (const auto& q : p)
    {
        minX = juce::jmin (minX, q.x);  maxX = juce::jmax (maxX, q.x);
        minY = juce::jmin (minY, q.y);  maxY = juce::jmax (maxY, q.y);
    }
    const hand::Point shift { margin - minX, margin - minY };
    for (auto& q : p)
        q = q + shift;
    elbow = elbow + shift;
    armEnd = armEnd + shift;
    origin = { shift.x, shift.y };

    const auto w = juce::roundToInt (maxX - minX + margin * 2.0f), h = juce::roundToInt (maxY - minY + margin * 2.0f);
    juce::Image image (juce::Image::ARGB, juce::jmax (1, w), juce::jmax (1, h), true, juce::SoftwareImageType());

    // Five fingers and a palm. Short, round, child-like: the radii do that.
    std::array<std::array<Capsule, 3>, 5> fingers;
    static constexpr float thick[] { 0.172f, 0.166f, 0.172f, 0.164f, 0.145f };
    for (std::size_t f = 0; f < 5; ++f)
    {
        const auto base = 1 + f * 4;
        for (std::size_t s = 0; s < 3; ++s)
            fingers[f][s] = { p[base + s], p[base + s + 1], size * thick[f] * (1.06f - 0.03f * (float) s), size * thick[f] * (s == 2 ? 0.88f : 1.03f - 0.03f * (float) s) };
    }
    // The palm is wider than its bones and round at the bottom, like a balloon.
    const auto across = [&] (std::size_t knuckle, float along) { return p[0] + (p[knuckle] - p[0]) * along; };
    const std::array<Capsule, 6> palm { { { across (5, 0.45f), across (5, 0.94f), size * 0.36f, size * 0.21f },
                                          { across (9, 0.45f), across (9, 0.94f), size * 0.42f, size * 0.23f },
                                          { across (13, 0.45f), across (13, 0.94f), size * 0.42f, size * 0.23f },
                                          { across (17, 0.45f), across (17, 0.92f), size * 0.38f, size * 0.22f },
                                          { p[5], p[17], size * 0.19f, size * 0.18f },
                                          { across (9, 0.12f), across (9, 0.5f), size * 0.36f, size * 0.46f } } };

    const auto stride = w + 1;
    std::vector<float> field ((size_t) (stride * (h + 1)), 1.0e6f), creases ((size_t) (stride * (h + 1)), 0.0f);
    const Capsule arm { across (9, 0.1f), elbow, size * 0.31f, size * 0.50f };
    const Capsule nearHand { across (9, 0.5f), across (9, 1.0f), size * 1.45f, size * 1.45f }, nearArm { p[0], armEnd, size * 0.6f, size * 0.6f };
    for (int y = 0; y <= h; ++y)
        for (int x = 0; x <= w; ++x)
        {
            const auto fx = (float) x, fy = (float) y;
            const bool byHand = distanceTo (nearHand, fx, fy) < 0.0f;
            if (! byHand && distanceTo (nearArm, fx, fy) > 0.0f)
                continue;   // nothing near: no work
            auto d = 1.0e6f, crease = 0.0f;
            if (byHand)
                for (const auto& c : palm)
                    d = smoothMin (d, distanceTo (c, fx, fy), size * 0.12f);
            d = smoothMin (d, distanceTo (arm, fx, fy), size * 0.22f);
            if (byHand)
            {
                const auto back = juce::jlimit (0.0f, 1.0f, (d / size + 0.10f) / 0.12f);   // folded fingers are on the far side
                for (const auto& finger : fingers)
                {
                    const auto first = distanceTo (finger[0], fx, fy);
                    const auto outer = juce::jmin (distanceTo (finger[1], fx, fy), distanceTo (finger[2], fx, fy));
                    if (outer < 0.0f)   // the finger's own edge still shows where it lies over another one
                        crease = juce::jmax (crease, back * std::pow (juce::jlimit (0.0f, 1.0f, 1.0f + outer / (size * 0.055f)), 2.0f));
                    d = smoothMin (d, juce::jmin (first, outer), size * 0.10f);
                }
            }
            const auto i = (size_t) (y * stride + x);
            field[i] = d;
            creases[i] = crease;
        }

    juce::Image::BitmapData data (image, juce::Image::BitmapData::writeOnly);
    const auto flow = (float) std::fmod (pose.time * 0.12, 1.0);
    const auto length = juce::jmax (1.0f, (elbow - p[0]).length());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const auto i = (size_t) (y * stride + x);
            const auto d = field[i];
            const auto cover = juce::jlimit (0.0f, 1.0f, 0.5f - d);
            if (cover <= 0.0f)
                continue;

            const auto gx = field[i + 1] - d, gy = field[i + (size_t) stride] - d;   // points outwards
            const auto depth = juce::jmax (0.0f, -d) / size;
            const auto rim = std::exp (-depth * 17.0f), wide = std::exp (-depth * 6.0f);
            const auto angle = std::atan2 (gy, gx);
            const auto nx = (float) x / size, ny = (float) y / size;
            const auto colour = film (depth * 3.2f + 0.24f * std::sin (nx * 2.3f + ny * 1.4f + flow * 6.28f)
                                      + 0.18f * std::sin (angle * 2.0f) + 0.10f * std::sin (ny * 5.1f - nx * 2.0f) + flow);

            // Light from the upper left, and its small reflection opposite.
            const auto facing = -(gx * 0.66f + gy * 0.75f);
            const auto band = std::exp (-std::pow ((depth - 0.075f) / 0.028f, 2.0f));
            const auto shine = band * std::pow (juce::jmax (0.0f, facing), 5.0f) + 0.35f * band * std::pow (juce::jmax (0.0f, -facing), 8.0f);

            // The arm melts away towards the user.
            const auto along = (((float) x - p[0].x) * way.x + ((float) y - p[0].y) * way.y) / length;
            const auto fade = juce::jlimit (0.0f, 1.0f, (0.62f - along) / 0.52f);
            const auto alpha = cover * fade * fade * (3.0f - 2.0f * fade) * juce::jlimit (0.0f, 0.94f, 0.09f + 0.60f * rim + 0.24f * wide + 0.38f * creases[i] * (1.0f - rim) + 0.85f * shine);
            const auto white = juce::jlimit (0.0f, 1.0f, 0.28f * rim + shine);
            const auto mix = [&] (float c) { return (juce::uint8) juce::roundToInt (255.0f * alpha * (c + (1.0f - c) * white)); };
            reinterpret_cast<juce::PixelARGB*> (data.getPixelPointer (x, y))
                ->setARGB ((juce::uint8) juce::roundToInt (255.0f * alpha), mix (colour[0]), mix (colour[1]), mix (colour[2]));
        }
    return image;
}

juce::Rectangle<int> BubbleHand::area() const
{
    const auto left = pointer - origin / pictureScale;
    return juce::Rectangle<float> (left.x, left.y, (float) picture.getWidth() / pictureScale, (float) picture.getHeight() / pictureScale)
        .getSmallestIntegerContainer().getUnion (juce::Rectangle<float> (44.0f, 44.0f).withCentre (pointer).getSmallestIntegerContainer()).expanded (2);
}

void BubbleHand::show (const hand::HandPose& pose, juce::Point<float> newPointer, bool isClosed, float nearness)
{
    if (picture.isValid())
        repaint (area());
    const juce::Point<float> body ((float) getWidth() * 0.5f - newPointer.x, (float) getHeight() * 1.35f - newPointer.y);
    picture = render (pose, shownSize * pictureScale * juce::jlimit (0.6f, 1.4f, nearness), body, origin);
    pointer = newPointer;
    closed = isClosed;
    setVisible (true);
    repaint (area());
}

void BubbleHand::moveTo (juce::Point<float> newPointer)
{
    if (! picture.isValid() || newPointer.getDistanceFrom (pointer) < 0.2f)
        return;
    repaint (area());
    pointer = newPointer;
    repaint (area());
}

void BubbleHand::hide()
{
    picture = {};
    setVisible (false);
}

void BubbleHand::paint (juce::Graphics& g)
{
    if (! picture.isValid())
        return;
    const auto left = pointer - origin / pictureScale;
    g.setOpacity (1.0f);
    g.drawImageTransformed (picture, juce::AffineTransform::scale (1.0f / pictureScale).translated (left.x, left.y));

    // The exact spot a click goes to: a hand is too big to aim with.
    const auto r = closed ? 6.0f : 11.0f;
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.drawEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (pointer), 3.5f);
    g.setColour (juce::Colours::white.withAlpha (0.95f));
    g.drawEllipse (juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (pointer), 1.6f);
    if (closed)
        g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre (pointer));
}
} // namespace aurora::desktop
