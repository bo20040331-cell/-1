// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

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

    bool operator== (const AgentInfo& o) const { return id == o.id && ai == o.ai && name == o.name && status == o.status && connected == o.connected; }
};

/** An AI as a small planet. The look is generated from the id: random, but the
    same AI always gets the same planet. Not connected: a dark, empty globe. */
class PlanetButton final : public juce::Button
{
public:
    explicit PlanetButton (const AgentInfo&);

    void setInfo (const AgentInfo&);
    const AgentInfo& getInfo() const noexcept { return info; }
    void setSelected (bool);

    /** The planet alone, for tests: a square picture with a transparent background. */
    static juce::Image makePlanet (const juce::String& id, int size);
    static juce::int64 seedFor (const juce::String& id) { return id.hashCode64(); }

    static constexpr int labelHeight = 40;

    void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    void resized() override;

private:
    AgentInfo info;
    juce::Image planet;
    bool selected = false;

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

    /** A planet was clicked. */
    std::function<void (const juce::String& id)> onSelected;
    /** "Make a planet" was clicked. */
    std::function<void()> onCreate;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    std::vector<std::unique_ptr<PlanetButton>> planets;
    juce::String selectedId;
    juce::TextButton createButton { juce::String::fromUTF8 ("＋ 生出星球") };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AgentSky)
};
} // namespace aurora::desktop
