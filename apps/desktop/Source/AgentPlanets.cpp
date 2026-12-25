// SPDX-License-Identifier: AGPL-3.0-only
#include "AgentPlanets.h"
#include "Theme.h"

#include <algorithm>

namespace aurora::desktop
{
namespace { constexpr float globeShare = 0.67f; }   // globe / picture size: the rest is for the rings

PlanetButton::PlanetButton (const AgentInfo& i) : juce::Button (i.name), info (i), orb (ParticleOrb::Style::planet (seedFor (i.id)))
{
    orb.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (orb);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setInfo (i);
}

void PlanetButton::setInfo (const AgentInfo& i)
{
    info = i;
    setTitle (info.name + ", " + info.status);
    setTooltip (info.status);
    updateOrb();
    repaint();
}

void PlanetButton::setSelected (bool s)
{
    selected = s;
    repaint();
}

void PlanetButton::setReducedMotion (bool reduced)
{
    reducedMotion = reduced;
    updateOrb();
}

void PlanetButton::setSounding (float level)
{
    orb.setState (level > 0.0f ? ParticleOrb::State::speak : ParticleOrb::State::rest);
    orb.setLevel (level);
}

void PlanetButton::updateOrb()
{
    orb.setAlpha (info.connected ? 1.0f : 0.45f);
    orb.setReducedMotion (reducedMotion || ! info.connected);
}

void PlanetButton::resized()
{
    const auto area = getLocalBounds().withTrimmedBottom (labelHeight);
    const auto size = juce::jmax (0, juce::jmin (area.getWidth(), area.getHeight()));
    orb.setBounds (area.withSizeKeepingCentre (size, size));
}

void PlanetButton::paintButton (juce::Graphics& g, bool highlighted, bool)
{
    const auto label = getLocalBounds().removeFromBottom (labelHeight);
    const auto size = (float) orb.getWidth() * globeShare;
    const auto globe = orb.getBounds().toFloat().withSizeKeepingCentre (size, size);

    if (selected || highlighted || hasKeyboardFocus (false))
    {
        g.setColour (theme::text.withAlpha (selected ? 0.55f : 0.25f));
        g.drawEllipse (globe.expanded (5.0f), 1.0f);
    }
    g.setColour (info.connected ? theme::text : theme::dimText);
    g.setFont (juce::FontOptions (14.0f));
    g.drawText (info.name, label.withHeight (20), juce::Justification::centred, true);
    g.setColour (theme::dimText);
    g.setFont (juce::FontOptions (13.0f));
    g.drawFittedText (info.doing.isNotEmpty() ? info.doing
                                              : juce::String::fromUTF8 (info.connected ? "已接上" : info.ai.isEmpty() ? "空的，放一个 AI" : "还没接上"),
                      label.withTrimmedTop (20).withHeight (16), juce::Justification::centred, 1, 0.7f);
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
        p->setReducedMotion (reducedMotion);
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

void AgentSky::setReducedMotion (bool reduced)
{
    reducedMotion = reduced;
    for (auto& p : planets)
        p->setReducedMotion (reduced);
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
