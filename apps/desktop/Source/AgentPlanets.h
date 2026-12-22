// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "ParticleOrb.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <vector>

namespace aurora::desktop
{
/** One planet and the AI on it, as AI Studio and the start screen show it. */
struct AgentInfo
{
    juce::String id;       ///< the planet's own id; decides what it looks like
    juce::String ai;       ///< the AI's key (see PlanetList); empty: nobody lives there yet
    juce::String name;     ///< what the user calls it, else the AI's name
    juce::String status;
    bool connected = false;

    /** One of the light instrument's players: they follow rules, no AI lives there. */
    static constexpr const char* player = "player";
    bool isPlayer() const { return ai == player; }

    bool operator== (const AgentInfo& o) const { return id == o.id && ai == o.ai && name == o.name && status == o.status && connected == o.connected; }
};

/** An AI as a small planet: the same glass sphere as AURORA's orb, in its own
    colours and rings. The look comes from the planet's id: random, but it stays.
    Not connected: dim, and it does not move. */
class PlanetButton final : public juce::Button
{
public:
    explicit PlanetButton (const AgentInfo&);

    void setInfo (const AgentInfo&);
    const AgentInfo& getInfo() const noexcept { return info; }
    void setSelected (bool);
    void setReducedMotion (bool);
    /** 0..1: its light grows, for one that plays. */
    void setSounding (float level);

    static juce::int64 seedFor (const juce::String& id) { return id.hashCode64(); }

    static constexpr int labelHeight = 40;

    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    void resized() override;

private:
    AgentInfo info;
    void updateOrb();
    ParticleOrb orb;
    bool selected = false, reducedMotion = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PlanetButton)
};

/** AI Studio's sky: the planets, scattered, and a button that makes a new one. */
class AgentSky final : public juce::Component
{
public:
    AgentSky();

    void setAgents (const std::vector<AgentInfo>&);
    const std::vector<std::unique_ptr<PlanetButton>>& getPlanets() const noexcept { return planets; }
    void select (const juce::String& id);
    void setReducedMotion (bool);

    /** A planet was clicked. */
    std::function<void (const juce::String& id)> onSelected;
    /** "Make a planet" was clicked. */
    std::function<void()> onCreate;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    std::vector<std::unique_ptr<PlanetButton>> planets;
    juce::String selectedId;
    bool reducedMotion = false;
    juce::TextButton createButton { juce::String::fromUTF8 ("＋ 生出星球") };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AgentSky)
};
} // namespace aurora::desktop
