// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "AgentPlanets.h"
#include "AuroraPresence.h"
#include "ParticleOrb.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace aurora::desktop
{
/** The first thing AURORA shows: the time, the orb and a dock with New, Open,
    Continue, the improvisation studio and Settings, and a way back to the project
    that is already open. Only shows things and reports clicks. */
class HomeScreen final : public juce::Component,
                         private juce::Timer
{
public:
    HomeScreen();

    std::function<void()> onNew, onOpen, onLight, onClaude, onSettings, onResume;
    std::function<void (const juce::File&)> onRecent;

    ParticleOrb& getOrb() noexcept { return orb; }
    void setRecentProjects (const juce::StringArray& paths) { recentPaths = paths; }
    /** The orb is Aurora's planet: bright while its brain is connected, dimmer
        while it is not. Its state decides the line under it. */
    void setState (ParticleOrb::State, AuroraPresence);
    /** Offers the way back; not at launch, when there is nothing to go back to. */
    void setCanResume (bool can) { resumeButton.setVisible (can); }
    juce::Button& getResumeButton() noexcept { return resumeButton; }
    juce::Button& getLightButton() noexcept { return lightButton; }
    juce::Button& getClaudeButton() noexcept { return claudeButton; }
    /** AI apps may act by themselves: the button says so. */
    void setClaudeActing (bool);
    /** Every other connected AI is a small planet around the orb. */
    void setAgents (const std::vector<AgentInfo>&);
    const std::vector<std::unique_ptr<PlanetButton>>& getPlanets() const noexcept { return planets; }
    void setReducedMotion (bool);
    /** A small planet was clicked. */
    std::function<void (const juce::String& id)> onAgent;
    juce::String getSpokenLine() const { return spokenLine.getText(); }
    juce::String getBrainLine() const { return brainLine.getText(); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

    /** The greeting for an hour of the day, 0..23. */
    static juce::String greetingFor (int hour);

private:
    class DockButton final : public juce::Button
    {
    public:
        enum class Icon { add, folder, clock, note, sliders, spark };
        DockButton (const juce::String& text, Icon);
        void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    private:
        Icon icon;
    };

    void placePlanets();
    void showBrain();
    void timerCallback() override;
    void updateClock();
    void showRecentMenu();
    void drawBackground();

    juce::Image background;
    ParticleOrb orb { false };
    juce::Label clock, greeting, spokenLine, brainLine;
    DockButton newButton, openButton, recentButton, lightButton, claudeButton, settingsButton;
    juce::TextButton resumeButton { juce::String::fromUTF8 ("← 回到专案") };
    std::vector<std::unique_ptr<PlanetButton>> planets;
    bool reducedMotion = false;
    juce::Rectangle<int> dock;
    juce::StringArray recentPaths;
    ParticleOrb::State state = ParticleOrb::State::rest;
    AuroraPresence presence = AuroraPresence::away;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HomeScreen)
};
} // namespace aurora::desktop
