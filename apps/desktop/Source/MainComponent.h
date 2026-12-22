// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "TransportBar.h"
#include "Workspaces.h"
#include "ParticleOrb.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::desktop
{

/** Window content: transport bar on top, workspace tabs, status bar at the
    bottom. Layout and drawing only; behaviour lives in AppController. */
class MainComponent final : public juce::Component, private juce::MouseListener, private juce::Timer
{
public:
    explicit MainComponent (juce::String buildAndAudioStatus);
    void setPlaytestAutoApproveBannerVisible (bool visible);
    void showHomeScreen (bool visible = true);
    bool isHomeScreenVisible() const noexcept { return homeVisible; }
    void clickHomeNew() { homeNew.triggerClick(); }
    std::function<void()> onHomeNew, onHomeOpen, onHomeSettings;
    std::function<void (const juce::File&)> onHomeRecent;
    void setBrainConnected (bool connected);
    void setBodyState (ParticleOrb::State, float level, double beat, bool playing, bool connected);
    void setRecentProjects (const juce::StringArray& paths);

    TransportBar& getTransportBar() noexcept     { return transportBar; }
    WorkspaceTabs& getWorkspaces() noexcept      { return workspaces; }
    ParticleOrb& getAssistantOrb() noexcept { return orb; }

    /** Left-hand side of the status bar: build and audio device. */
    void setBuildStatus (const juce::String&);

    /** Right-hand side of the status bar: the latest message for the user. */
    void showStatusMessage (const juce::String&, bool isError = false);
    const juce::String& getStatusMessage() const noexcept { return statusMessage; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void timerCallback() override;

private:
    TransportBar transportBar;
    WorkspaceTabs workspaces;
    ParticleOrb orb { true };
    ParticleOrb homeOrb { false };
    juce::Component assistantPopup;
    bool orbHidden = false, reducedMotion = false;
    juce::TextButton homeNew { "✚\n新建" }, homeOpen { "▱\n開啟" }, homeRecent { "◷\n接著做" }, homeSettings { "⚙\n設定" };
    bool homeVisible = true, brainConnected = false;
    ParticleOrb::State bodyOrbState = ParticleOrb::State::rest;
    float bodyLevel = 0.0f;
    double bodyBeat = 0.0;
    bool bodyPlaying = false, bodyConnected = false;
    juce::StringArray recentPaths;

    juce::String buildStatus, statusMessage;
    bool statusIsError = false;
    juce::Rectangle<int> statusBarArea;
    bool playtestAutoApproveBannerVisible = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

} // namespace aurora::desktop
