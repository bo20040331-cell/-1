// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "AssistantPopup.h"
#include "HandControl.h"
#include "HomeScreen.h"
#include "LightView.h"
#include "ParticleOrb.h"
#include "TransportBar.h"
#include "Workspaces.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::desktop
{

/** Window content: transport bar on top, workspace tabs, status bar at the
    bottom, the assistant orb in the corner, and the start screen over all of it.
    Layout and drawing only; behaviour lives in AppController. */
class MainComponent final : public juce::Component
{
public:
    explicit MainComponent (juce::String buildAndAudioStatus);
    void setPlaytestAutoApproveBannerVisible (bool visible);

    void showHomeScreen (bool visible = true);
    bool isHomeScreenVisible() const noexcept    { return home.isVisible(); }

    /** What both orbs show, and how much of Aurora is here. Cheap: called for every frame. */
    void setBodyState (ParticleOrb::State, float level, double beat, bool playing, AuroraPresence);

    void setOrbPreferences (bool hidden, bool reducedMotion);
    bool isOrbHidden() const noexcept            { return orbHidden; }
    bool isMotionReduced() const noexcept        { return reducedMotion; }
    /** The user hid or recalled the orb, or switched the movement. */
    std::function<void()> onOrbPreferencesChanged;

    void showAssistantPopup (bool visible);
    std::function<void()> onAssistantOpened;

    TransportBar& getTransportBar() noexcept     { return transportBar; }
    WorkspaceTabs& getWorkspaces() noexcept      { return workspaces; }
    HomeScreen& getHomeScreen() noexcept         { return home; }
    ParticleOrb& getAssistantOrb() noexcept      { return orb; }
    HandControl& getHandControl() noexcept       { return handControl; }
    LightView& getLightView() noexcept           { return lightView; }
    /** Lives here because it has to outlive the audio callback, which AppController owns. */
    jam::LightInstrument& getLightInstrument() noexcept { return lightInstrument; }
    void showLightView (bool visible);
    AssistantPopup& getAssistantPopup() noexcept { return popup; }

    /** Left-hand side of the status bar: build and audio device. */
    void setBuildStatus (const juce::String&);

    /** Right-hand side: result of the last action, or an error (shown in red). */
    void showStatusMessage (const juce::String&, bool isError = false);
    const juce::String& getStatusMessage() const noexcept { return statusMessage; }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void showOrbMenu();
    void changeOrbPreferences (bool hidden, bool reduced);
    void placeAssistant();

    TransportBar transportBar;
    WorkspaceTabs workspaces;
    HomeScreen home;
    ParticleOrb orb { true };
    AssistantPopup popup { workspaces.getAssistantPanel() };
    bool orbHidden = false, reducedMotion = false, brainConnected = false;

    juce::String buildStatus, statusMessage;
    bool statusIsError = false;
    bool playtestAutoApproveBannerVisible = false;
    juce::Rectangle<int> statusBarArea;
    jam::LightInstrument lightInstrument;
    jam::MidiTap midiTap;
    MidiBandOutput midiOutput { midiTap };      // after the tap: closes before it goes
    LightView lightView { lightInstrument };
    HandControl handControl { *this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

} // namespace aurora::desktop
