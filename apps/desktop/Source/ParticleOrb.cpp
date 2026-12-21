// SPDX-License-Identifier: AGPL-3.0-only
#include "ParticleOrb.h"
#include "Theme.h"
#include <cmath>

namespace aurora::desktop
{
ParticleOrb::ParticleOrb (bool small)
{
    pointCount = small ? dots.size() / 6 : dots.size();
    // Fibonacci sphere: fixed storage and deterministic placement, no paint-time allocation.
    constexpr float golden = 2.39996323f;
    for (std::size_t i = 0; i < dots.size(); ++i)
    {
        const auto y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(dots.size());
        const auto radius = std::sqrt (juce::jmax (0.0f, 1.0f - y * y));
        const auto angle = golden * static_cast<float>(i);
        const auto e = static_cast<float> ((i * 2654435761u) & 65535u) / 65535.0f;
        dots[i] = { std::cos (angle) * radius, y, std::sin (angle) * radius,
                    0.06f + 0.94f * std::pow (e, 0.8f) };
    }
    startTimerHz (30);
}

void ParticleOrb::setState (State next)
{
    if (state == next) return;
    state = next;
    switch (next)
    {
        case State::rest:   targetBlend = 0.12f; break;
        case State::listen: targetBlend = 0.48f; break;
        case State::think:  targetBlend = 0.68f; break;
        case State::speak:  targetBlend = 1.0f; break;
        case State::play:   targetBlend = 0.82f; break;
    }
}

void ParticleOrb::setLevel (float value)
{
    level = juce::jlimit (0.0f, 1.0f, value);
}

void ParticleOrb::setBeat (double position, bool playing)
{
    beatPosition = position;
    beatPlaying = playing;
}

void ParticleOrb::setReducedMotion (bool enabled)
{
    reducedMotion = enabled;
    if (enabled) { blend = targetBlend; repaint(); }
}

void ParticleOrb::timerCallback()
{
    if (! isShowing() || getWidth() <= 0 || getHeight() <= 0) return;
    if (! reducedMotion)
    {
        const auto speed = beatPlaying ? 0.045f : state == State::think ? 0.012f : 0.025f;
        phase += speed;
        blend += (targetBlend - blend) * 0.0833333f; // about 400 ms at 30 Hz
    }
    repaint();
}

void ParticleOrb::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto diameter = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.82f;
    const auto r = diameter * 0.5f;
    const auto centre = bounds.getCentre();
    g.setColour (theme::orbCore.withAlpha (0.16f));
    g.fillEllipse (centre.x - r * 0.63f, centre.y - r * 0.52f, r * 1.26f, r * 1.34f);
    juce::ColourGradient glass (theme::orbGlassLight.withAlpha (0.7f), centre.x - r * 0.5f, centre.y - r * 0.8f,
                                theme::orbGlassDark.withAlpha (0.72f), centre.x + r * 0.7f, centre.y + r * 0.8f, true);
    glass.addColour (0.55, theme::orbGlassMid.withAlpha (0.62f));
    g.setGradientFill (glass);
    g.fillEllipse (centre.x - r, centre.y - r, diameter, diameter);

    const auto count = pointCount;
    const auto spin = reducedMotion ? 0.0f : phase;
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto& d = dots[i];
        const auto angle = spin * (0.65f + d.energy * 0.7f);
        const auto x = d.x * std::cos (angle) - d.z * std::sin (angle);
        const auto z = d.x * std::sin (angle) + d.z * std::cos (angle);
        const auto depth = 3.0f / (3.0f - z * 0.75f);
        const auto px = centre.x + x * r * depth;
        const auto py = centre.y + (d.y * std::cos (0.26f) - z * std::sin (0.26f)) * r * depth;
        auto colour = z < 0.0f ? theme::orbLavender : (d.energy < 0.28f ? theme::orbCore : theme::orbRose);
        const auto light = juce::jlimit (0.20f, 0.95f, 0.48f + z * 0.28f + d.energy * 0.2f);
        colour = colour.withMultipliedAlpha (light * (z < 0.0f ? 0.55f : 1.0f));
        const auto pulseRate = beatPlaying ? 4.0f : 2.0f;
        const auto beatPulse = beatPlaying ? static_cast<float> (std::sin (beatPosition * juce::MathConstants<double>::twoPi)) : 0.0f;
        const auto pulse = 1.0f + (blend * 0.12f + level * 0.08f) * std::sin (phase * pulseRate + beatPulse);
        const auto size = juce::jmax (0.7f, (1.0f + z * 0.3f) * d.energy * 2.1f * pulse);
        g.setColour (colour);
        g.fillEllipse (px - size, py - size, size * 2.0f, size * 2.0f);
    }

    // Elliptical tilted orbit, drawn as a continuous path with one moving highlight.
    juce::Path ring;
    for (int i = 0; i <= 180; ++i)
    {
        const auto a = juce::MathConstants<float>::twoPi * static_cast<float>(i) / 180.0f;
        const auto x = std::cos (a + phase * 0.22f) * r * 1.12f;
        const auto y = std::sin (a + phase * 0.22f) * r * 1.12f;
        const auto rx = centre.x + x * std::cos (0.23f) - y * std::sin (0.30f);
        const auto ry = centre.y + y * std::cos (0.23f) * 0.48f;
        if (i == 0) ring.startNewSubPath (rx, ry); else ring.lineTo (rx, ry);
    }
    g.setColour (theme::orbRing.withAlpha (0.48f));
    g.strokePath (ring, juce::PathStrokeType (1.0f));
    g.setColour (theme::orbHighlight.withAlpha (0.8f));
    g.strokePath (ring, juce::PathStrokeType (1.5f));
}
}
