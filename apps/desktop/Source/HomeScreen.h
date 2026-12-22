// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "ParticleOrb.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace aurora::desktop
{
/** The first thing AURORA shows: the time, the orb and a dock with New, Open,
    Continue and Settings. Only shows things and reports clicks. */
class HomeScreen final : public juce::Component,
                         private juce::Timer
{
public:
    HomeScreen();

    std::function<void()> onNew, onOpen, onSettings;
    std::function<void (const juce::File&)> onRecent;

    ParticleOrb& getOrb() noexcept { return orb; }
    void setRecentProjects (const juce::StringArray& paths) { recentPaths = paths; }
    /** The orb's state decides the line under it. */
    void setState (ParticleOrb::State, bool brainConnected);
    juce::String getSpokenLine() const { return spokenLine.getText(); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

    /** The greeting for an hour of the day, 0..23. */
    static juce::String greetingFor (int hour);

private:
    class DockButton final : public juce::Button
    {
    public:
        enum class Icon { add, folder, clock, sliders };
        DockButton (const juce::String& text, Icon);
        void paintButton (juce::Graphics&, bool highlighted, bool down) override;
    private:
        Icon icon;
    };

    void timerCallback() override;
    void updateClock();
    void showRecentMenu();
    void drawBackground();

    juce::Image background;
    ParticleOrb orb { false };
    juce::Label clock, greeting, spokenLine, brainLine;
    DockButton newButton, openButton, recentButton, settingsButton;
    juce::Rectangle<int> dock;
    juce::StringArray recentPaths;
    ParticleOrb::State state = ParticleOrb::State::rest;
    bool connected = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (HomeScreen)
};
} // namespace aurora::desktop
