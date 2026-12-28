// SPDX-License-Identifier: AGPL-3.0-only
#include "../../apps/desktop/Source/ParticleOrb.h"
#include <catch2/catch_test_macros.hpp>

using aurora::desktop::ParticleOrb;

namespace
{
juce::Image draw (ParticleOrb& orb)
{
    juce::Image image (juce::Image::ARGB, orb.getWidth(), orb.getHeight(), true, juce::SoftwareImageType());
    juce::Graphics g (image);
    orb.paint (g);
    return image;
}

int differentPixels (const juce::Image& a, const juce::Image& b)
{
    int count = 0;
    for (int y = 0; y < a.getHeight(); ++y)
        for (int x = 0; x < a.getWidth(); ++x)
            count += a.getPixelAt (x, y) != b.getPixelAt (x, y) ? 1 : 0;
    return count;
}
}

TEST_CASE ("The orb draws a glass sphere in every state and at both sizes", "[ui][orb]")
{
    for (const bool small : { false, true })
    {
        ParticleOrb orb (small);
        orb.setBounds (0, 0, small ? 84 : 300, small ? 84 : 280);
        for (const auto state : { ParticleOrb::State::rest, ParticleOrb::State::listen, ParticleOrb::State::think,
                                  ParticleOrb::State::speak, ParticleOrb::State::play })
        {
            orb.setState (state);
            orb.setLevel (1.5f);   // out of range is clamped
            orb.setBeat (12.5, true);
            orb.advance (0.5);
            const auto image = draw (orb);
            CHECK (image.getPixelAt (image.getWidth() / 2, image.getHeight() / 2).getAlpha() > 150);
            CHECK (image.getPixelAt (0, 0).getAlpha() == 0);   // round, not a box
        }
    }
}

TEST_CASE ("The orb moves with time, and stands still with reduced motion", "[ui][orb]")
{
    ParticleOrb orb (false);
    orb.setBounds (0, 0, 300, 280);
    const auto first = draw (orb);
    CHECK (differentPixels (first, draw (orb)) == 0);
    orb.advance (0.2);
    CHECK (differentPixels (first, draw (orb)) > 500);

    orb.setReducedMotion (true);
    const auto still = draw (orb);
    orb.setLevel (1.0f);
    orb.setBeat (3.0, true);
    CHECK (differentPixels (still, draw (orb)) == 0);
}

TEST_CASE ("Only the sphere takes the mouse, and the small orb is lighter", "[ui][orb]")
{
    ParticleOrb large (false), small (true);
    large.setBounds (0, 0, 300, 280);
    small.setBounds (0, 0, 84, 84);
    CHECK (large.hitTest (150, 130));
    CHECK_FALSE (large.hitTest (4, 4));
    CHECK_FALSE (small.hitTest (2, 2));
    CHECK (small.getNumParticles() < large.getNumParticles() / 2);
    ParticleOrb empty (true);
    CHECK_NOTHROW (empty.setState (ParticleOrb::State::think));
}
