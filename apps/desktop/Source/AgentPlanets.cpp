// SPDX-License-Identifier: AGPL-3.0-only
#include "AgentPlanets.h"
#include "Theme.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace aurora::desktop
{
namespace
{
    /** Smooth random field on a small grid, about 0..1. */
    class Noise
    {
    public:
        explicit Noise (juce::Random& r) { for (auto& v : grid) v = r.nextFloat(); }

        float at (float x, float y) const
        {
            float sum = 0.0f, weight = 0.55f;
            for (int octave = 0; octave < 4; ++octave)
            {
                sum += weight * single (x, y);
                x = x * 2.03f + 7.1f;
                y = y * 2.03f + 3.7f;
                weight *= 0.5f;
            }
            return sum;
        }

    private:
        float single (float x, float y) const
        {
            const auto fx = std::floor (x), fy = std::floor (y);
            const auto ease = [] (float t) { return t * t * (3.0f - 2.0f * t); };
            const auto tx = ease (x - fx), ty = ease (y - fy);
            const auto cell = [this] (int cx, int cy) { return grid[(size_t) (((cy & 15) << 4) | (cx & 15))]; };
            const auto ix = (int) fx, iy = (int) fy;
            return juce::jmap (ty, juce::jmap (tx, cell (ix, iy), cell (ix + 1, iy)),
                                   juce::jmap (tx, cell (ix, iy + 1), cell (ix + 1, iy + 1)));
        }
        std::array<float, 256> grid {};
    };

    struct Look { juce::uint32 dark, light; };
    // Quiet, natural tones: grey rock, sand, ice, rust, moss, slate, bone, plum.
    constexpr Look looks[] { { 0xff4a4a50, 0xffb4b2ae }, { 0xff7a5f45, 0xffdcc39c }, { 0xff5d7f92, 0xffe3eef2 },
                             { 0xff5e3227, 0xffc07a58 }, { 0xff3a4a3c, 0xff9fae8a }, { 0xff2f3b52, 0xff8b9dbd },
                             { 0xff8d857a, 0xfff1ebdf }, { 0xff4b3350, 0xffb08fae } };

    constexpr float bodyShare = 0.325f;   // globe radius / picture size: leaves room for a ring
}

juce::Image PlanetButton::makePlanet (const juce::String& id, int size)
{
    juce::Image image (juce::Image::ARGB, juce::jmax (8, size), juce::jmax (8, size), true);
    juce::Random random (seedFor (id));
    const Noise noise (random);
    const auto look = looks[random.nextInt ((int) std::size (looks))];
    const juce::Colour dark (look.dark), light (look.light);
    const bool banded = random.nextInt (3) == 0;      // a gas planet; the others are rock or ice
    const bool ringed = random.nextInt (3) == 0;
    const auto scale = 1.6f + random.nextFloat() * 1.8f;
    const auto tilt = (random.nextFloat() - 0.5f) * 1.2f;
    const auto bands = 5.0f + random.nextFloat() * 6.0f;
    const auto s = (float) image.getWidth(), c = s * 0.5f, radius = s * bodyShare;

    const auto ringHalf = [&] (bool front)
    {
        juce::Graphics g (image);
        for (int i = 0; i < 3; ++i)
        {
            const auto rx = radius * (1.30f + 0.09f * (float) i), ry = rx * 0.24f;
            juce::Path ring;
            ring.addCentredArc (c, c, rx, ry, tilt * 0.6f, front ? juce::MathConstants<float>::halfPi : -juce::MathConstants<float>::halfPi,
                                (front ? 1.5f : 0.5f) * juce::MathConstants<float>::pi, true);
            g.setColour (light.withAlpha (i == 1 ? 0.6f : 0.32f));
            g.strokePath (ring, juce::PathStrokeType (s * 0.018f));
        }
    };

    if (ringed)
        ringHalf (false);
    {
        juce::Image::BitmapData pixels (image, juce::Image::BitmapData::readWrite);
        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < image.getWidth(); ++x)
            {
                const auto dx = ((float) x + 0.5f - c) / radius, dy = ((float) y + 0.5f - c) / radius;
                const auto r = std::sqrt (dx * dx + dy * dy);
                const auto cover = juce::jlimit (0.0f, 1.0f, (1.0f - r) * radius + 0.5f);
                if (cover <= 0.0f)
                    continue;
                const auto z = std::sqrt (juce::jmax (0.0f, 1.0f - r * r));

                // Longitude and latitude on the tilted globe, so the pattern bends round it.
                const auto ux = dx * std::cos (tilt) + dy * std::sin (tilt), uy = dy * std::cos (tilt) - dx * std::sin (tilt);
                const auto lon = std::atan2 (ux, z + 0.0001f), lat = std::asin (juce::jlimit (-1.0f, 1.0f, uy));
                const auto rough = noise.at (lon * scale + 4.0f, lat * scale + 4.0f);
                auto tone = banded ? 0.5f + 0.5f * std::sin (lat * bands + rough * 2.4f)
                                   : juce::jlimit (0.0f, 1.0f, (rough - 0.3f) * 2.2f);

                const auto lit = juce::jlimit (0.0f, 1.0f, -0.55f * dx - 0.6f * dy + 0.62f * z);   // light from the upper left
                const auto shade = 0.16f + 0.95f * lit;
                const auto colour = dark.interpolatedWith (light, tone).withMultipliedBrightness (shade);
                pixels.setPixelColour (x, y, pixels.getPixelColour (x, y).overlaidWith (colour.withAlpha (cover)));
            }
    }
    if (ringed)
        ringHalf (true);
    return image;
}

PlanetButton::PlanetButton (const AgentInfo& i) : juce::Button (i.name), info (i)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setInfo (i);
}

void PlanetButton::setInfo (const AgentInfo& i)
{
    info = i;
    setTitle (info.name + ", " + info.status);
    setTooltip (info.status);
    repaint();
}

void PlanetButton::setSelected (bool s)
{
    selected = s;
    repaint();
}

void PlanetButton::resized()
{
    const auto size = juce::jmin (getWidth(), getHeight() - labelHeight);
    planet = size > 0 ? makePlanet (info.id, size * 2) : juce::Image();   // twice the size: sharp on high-DPI screens
}

void PlanetButton::paintButton (juce::Graphics& g, bool highlighted, bool down)
{
    auto area = getLocalBounds();
    const auto label = area.removeFromBottom (labelHeight);
    const auto size = (float) juce::jmin (area.getWidth(), area.getHeight());
    const auto box = area.toFloat().withSizeKeepingCentre (size, size);
    const auto globe = box.withSizeKeepingCentre (size * bodyShare * 2.0f, size * bodyShare * 2.0f);

    if (selected || highlighted || hasKeyboardFocus (false))
    {
        g.setColour (theme::text.withAlpha (selected ? 0.55f : 0.25f));
        g.drawEllipse (globe.expanded (6.0f), 1.0f);
    }
    if (info.connected)
    {
        g.setOpacity (down ? 0.8f : 1.0f);
        g.drawImage (planet, box);
    }
    else
    {
        g.setOpacity (0.38f);   // there, but dim until something is connected
        g.drawImage (planet, box);
        g.setColour (theme::dimText.withAlpha (0.5f));
        g.drawEllipse (globe, 1.0f);
    }

    g.setColour (info.connected ? theme::text : theme::dimText);
    g.setFont (juce::FontOptions (14.0f));
    g.drawText (info.name, label.withHeight (20), juce::Justification::centred, true);
    g.setColour (theme::dimText);
    g.setFont (juce::FontOptions (12.0f));
    g.drawText (juce::String::fromUTF8 (info.connected ? "已接上" : info.ai.isEmpty() ? "空的，放一个 AI" : "还没接上"), label.withTrimmedTop (20).withHeight (16),
                juce::Justification::centred, true);
}

//==============================================================================
AgentSky::AgentSky()
{
    setOpaque (true);
    createButton.setColour (juce::TextButton::buttonColourId, theme::button);
    createButton.setColour (juce::TextButton::textColourOffId, theme::text);
    createButton.onClick = [this] { if (onCreate) onCreate(); };
    addAndMakeVisible (createButton);
}

void AgentSky::setAgents (const std::vector<AgentInfo>& agents)
{
    const auto sameIds = [&]
    {
        if (agents.size() != planets.size())
            return false;
        for (size_t i = 0; i < agents.size(); ++i)
            if (planets[i]->getInfo().id != agents[i].id)
                return false;
        return true;
    };

    if (sameIds())
    {
        for (size_t i = 0; i < agents.size(); ++i)
            if (! (planets[i]->getInfo() == agents[i]))
                planets[i]->setInfo (agents[i]);
        return;
    }

    repaint();
    planets.clear();
    for (const auto& a : agents)
    {
        auto p = std::make_unique<PlanetButton> (a);
        p->setSelected (a.id == selectedId);
        p->onClick = [this, id = a.id] { if (onSelected) onSelected (id); };
        addAndMakeVisible (*p);
        planets.push_back (std::move (p));
    }
    resized();
}

void AgentSky::select (const juce::String& id)
{
    selectedId = id;
    for (auto& p : planets)
        p->setSelected (p->getInfo().id == id);
}

void AgentSky::resized()
{
    createButton.setBounds (getWidth() - 136, 12, 120, 34);
    const auto area = getLocalBounds().reduced (20, 10);
    if (area.isEmpty())
        return;

    // Scattered, not in a row: each planet tries random places (from its own id,
    // so it stays put) and takes the first that is free. A crowded sky gets smaller planets.
    for (float shrink = 1.0f; shrink > 0.3f; shrink *= 0.88f)
    {
        std::vector<juce::Rectangle<int>> placed { createButton.getBounds() };
        for (const auto& p : planets)
        {
            juce::Random random (PlanetButton::seedFor (p->getInfo().id));
            const auto size = juce::jmax (44, juce::roundToInt (shrink * (float) juce::jmin (190, area.getHeight() - PlanetButton::labelHeight)
                                                                 * (0.55f + 0.45f * random.nextFloat())));
            const auto w = juce::jmax (100, size), h = size + PlanetButton::labelHeight;
            if (w > area.getWidth() || h > area.getHeight())
                break;
            for (int attempt = 0; attempt < 120; ++attempt)
            {
                const juce::Rectangle<int> spot (area.getX() + random.nextInt (area.getWidth() - w + 1),
                                                 area.getY() + random.nextInt (area.getHeight() - h + 1), w, h);
                if (std::none_of (placed.begin(), placed.end(), [&] (const auto& other) { return other.expanded (8).intersects (spot); }))
                {
                    placed.push_back (spot);
                    break;
                }
            }
            if (placed.size() != (size_t) (&p - planets.data()) + 2)
                break;
        }
        if (placed.size() == planets.size() + 1)
        {
            for (size_t i = 0; i < planets.size(); ++i)
                planets[i]->setBounds (placed[i + 1]);
            return;
        }
    }

    // Far too many for the space: a plain grid, so that every one can still be reached.
    const auto grid = area.withTrimmedRight (130);
    const auto count = (int) planets.size();
    auto columns = juce::jmax (1, grid.getWidth() / 104);
    while (columns < count && grid.getHeight() / ((count + columns - 1) / columns) < PlanetButton::labelHeight + 16)
        ++columns;
    const auto w = juce::jmin (104, grid.getWidth() / columns), h = grid.getHeight() / ((count + columns - 1) / columns);
    for (int i = 0; i < count; ++i)
        planets[(size_t) i]->setBounds (grid.getX() + (i % columns) * w, grid.getY() + (i / columns) * h, w - 2, h);
}

void AgentSky::paint (juce::Graphics& g)
{
    g.setGradientFill (juce::ColourGradient (theme::homeMid, 0.0f, 0.0f, theme::homeEdge, 0.0f, (float) getHeight(), false));
    g.fillAll();
    juce::Random random (0x534b59);
    for (int i = 0; i < 90; ++i)
    {
        const auto x = random.nextFloat() * (float) getWidth(), y = random.nextFloat() * (float) getHeight(), bright = random.nextFloat();
        g.setColour (theme::text.withAlpha (0.08f + 0.30f * bright));
        g.fillEllipse (x, y, 1.0f + bright, 1.0f + bright);
    }
    if (planets.empty())
    {
        g.setColour (theme::dimText);
        g.setFont (juce::FontOptions (16.0f));
        g.drawText (juce::String::fromUTF8 ("这里还是空的。生出一颗星球，把你的 AI 放上去。"), getLocalBounds(), juce::Justification::centred, true);
    }
}
} // namespace aurora::desktop
