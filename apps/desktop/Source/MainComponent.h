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
class MainComponent final : public juce::Component, private juce::MouseListener
{
public:
    explicit MainComponent (juce::String buildAndAudioStatus);
    void setPlaytestAutoApproveBannerVisible (bool visible);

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

private:
    TransportBar transportBar;
    WorkspaceTabs workspaces;
    ParticleOrb orb { true };

    juce::String buildStatus, statusMessage;
    bool statusIsError = false;
    juce::Rectangle<int> statusBarArea;
    bool playtestAutoApproveBannerVisible = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

} // namespace aurora::desktop
