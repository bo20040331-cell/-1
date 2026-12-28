// SPDX-License-Identifier: AGPL-3.0-only
#include "MainComponent.h"

#include "Theme.h"

namespace aurora::desktop
{

MainComponent::MainComponent (juce::String status)
    : buildStatus (std::move (status))
{
    addAndMakeVisible (transportBar);
    addAndMakeVisible (workspaces);
    addAndMakeVisible (home);
    addAndMakeVisible (orb);
    addChildComponent (popup);
    addChildComponent (lightView);
    midiTap.setSent (1u << (int) jam::Player::piano);   // the piano player by default
    lightInstrument.setMidiTap (&midiTap);
    lightView.setMidiOutput (&midiOutput, &midiTap);

    handControl.isInstrumentAt = [this] (juce::Point<float> p) { return lightView.isOpen() && lightView.isSkyAt (lightView.getLocalPoint (this, p)); };
    handControl.onPlay = [this] (int hand, const HandControl::Playing& p) { lightView.play (hand, lightView.getLocalPoint (this, p.position), p.loudness); };
    lightView.onClose = [this] { showLightView (false); };
    orb.setTitle (juce::String::fromUTF8 ("跟 AURORA 说话"));
    orb.onClick = [this] { showAssistantPopup (! popup.isVisible()); };
    orb.onContextMenu = [this] { showOrbMenu(); };
    home.getOrb().onClick = [this] { showAssistantPopup (! popup.isVisible()); };
    popup.onClose = [this] { showAssistantPopup (false); };
    workspaces.getAssistantPanel().onStateChanged = [this] { popup.refresh(); };
    workspaces.onLayoutChanged = [this] { placeAssistant(); };
    transportBar.onAssistantOrbClicked = [this] { changeOrbPreferences (! orbHidden, reducedMotion); };

    setWantsKeyboardFocus (true);
    setSize (1280, 800);
}

void MainComponent::showHomeScreen (bool visible)
{
    if (home.isVisible() == visible)
        return;
    home.setVisible (visible);
    home.setCanResume (true);   // from now on there is a workspace to go back to
    popup.setVisible (false);
    resized();
    if (isShowing())
        grabKeyboardFocus();
}

void MainComponent::showLightView (bool visible)
{
    if (lightView.isOpen() == visible)
        return;
    popup.setVisible (false);
    lightView.setBounds (getLocalBounds());
    lightView.toFront (false);
    lightView.open (visible);
    if (! visible && isShowing())
        grabKeyboardFocus();
}

void MainComponent::setBodyState (ParticleOrb::State state, float level, double beat, bool playing, AuroraPresence presence)
{
    const auto connected = presence == AuroraPresence::here;
    home.setState (state, presence);
    lightView.setPresence (presence);
    orb.setState (state);
    for (auto* o : { &orb, &home.getOrb() })
    {
        o->setLevel (level);
        o->setBeat (beat, playing);
    }
    if (brainConnected != connected)
    {
        brainConnected = connected;
        repaint (statusBarArea);
    }
}

void MainComponent::setOrbPreferences (bool hidden, bool reduced)
{
    orbHidden = hidden;
    reducedMotion = reduced;
    orb.setReducedMotion (reduced);
    home.setReducedMotion (reduced);
    lightView.setReducedMotion (reduced);
    workspaces.getAIStudio().getSky().setReducedMotion (reduced);
    if (hidden)
        popup.setVisible (false);
    resized();
}

void MainComponent::changeOrbPreferences (bool hidden, bool reduced)
{
    setOrbPreferences (hidden, reduced);
    if (onOrbPreferencesChanged)
        onOrbPreferencesChanged();
}

void MainComponent::showOrbMenu()
{
    juce::PopupMenu menu;
    menu.addItem (1, juce::String::fromUTF8 ("隐藏小球（按上方 ● 叫回来）"));
    menu.addItem (2, juce::String::fromUTF8 ("减少动态"), true, reducedMotion);
    menu.addItem (3, juce::String::fromUTF8 ("回开始画面"));
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&orb),
                        [safe = juce::Component::SafePointer<MainComponent> (this)] (int id)
    {
        if (safe == nullptr)
            return;
        if (id == 1) safe->changeOrbPreferences (true, safe->reducedMotion);
        if (id == 2) safe->changeOrbPreferences (safe->orbHidden, ! safe->reducedMotion);
        if (id == 3) if (safe->transportBar.onHomeClicked) safe->transportBar.onHomeClicked();
    });
}

void MainComponent::showAssistantPopup (bool visible)
{
    if (visible)
    {
        placeAssistant();
        popup.open();
        if (onAssistantOpened)
            onAssistantOpened();
    }
    else
    {
        popup.setVisible (false);
        if (isShowing())
            grabKeyboardFocus();   // so shortcuts work again
    }
}

/** The orb sits above the bottom panel, the popup above the orb. */
void MainComponent::placeAssistant()
{
    const auto bottom = home.isVisible() ? getHeight() - 104 : workspaces.getBottom() - workspaces.getShownPanelHeight();
    orb.setVisible (! orbHidden && ! home.isVisible());
    orb.setBounds (getWidth() - 100, bottom - 100, 84, 84);

    if (lightView.isOpen())   // beside the say box; the conversation is in the other corner
        return popup.setBounds (getWidth() - 346, juce::jmax (70, getHeight() - 398), 330, juce::jmin (340, getHeight() - 78));
    const auto popupBottom = home.isVisible() ? bottom : bottom - 108;
    const auto height = juce::jlimit (200, 340, popupBottom - 12);
    popup.setBounds (getWidth() - 346, juce::jmax (8, popupBottom - height), 330, height);
}

void MainComponent::setBuildStatus (const juce::String& status)
{
    if (status == buildStatus)
        return;
    buildStatus = status;
    repaint (statusBarArea);
}

void MainComponent::showStatusMessage (const juce::String& message, bool isError)
{
    statusMessage = message;
    statusIsError = isError;
    lightView.showMessage (message);   // it covers the status bar
    repaint (statusBarArea);
}

void MainComponent::setPlaytestAutoApproveBannerVisible (bool visible)
{
    playtestAutoApproveBannerVisible = visible;
    repaint();
}

void MainComponent::paint (juce::Graphics& g)
{
    g.fillAll (theme::background);
    if (playtestAutoApproveBannerVisible)
    {
        auto banner = getLocalBounds().removeFromTop (34);
        g.setColour (theme::banner);
        g.fillRect (banner);
        g.setColour (theme::text);
        g.setFont (juce::FontOptions (13.0f).withStyle ("Bold"));
        g.drawText (juce::String::fromUTF8 ("試玩自動確認已開啟"), banner, juce::Justification::centred, false);
    }

    g.setColour (theme::statusBar);
    g.fillRect (statusBarArea);

    auto text = statusBarArea.reduced (10, 0);
    g.setFont (juce::FontOptions (13.0f));

    if (brainConnected)   // the brain hears the microphone: always say so
    {
        auto brain = text.removeFromRight (110);
        g.setColour (theme::wineSoft);
        g.fillEllipse (brain.removeFromLeft (20).toFloat().withSizeKeepingCentre (8.0f, 8.0f));
        g.drawText (juce::String::fromUTF8 ("大脑正在听"), brain, juce::Justification::centredLeft, false);
        text.removeFromRight (10);
    }

    g.setColour (statusIsError ? theme::error : theme::text);
    g.drawText (statusMessage, text.removeFromRight (text.getWidth() / 2), juce::Justification::centredRight, true);

    g.setColour (theme::dimText);
    g.drawText (buildStatus, text, juce::Justification::centredLeft, true);
}

void MainComponent::resized()
{
    home.setBounds (getLocalBounds());
    lightView.setBounds (getLocalBounds());
    workspaces.setVisible (! home.isVisible());
    transportBar.setVisible (! home.isVisible());

    auto area = getLocalBounds();
    statusBarArea = area.removeFromBottom (26);
    if (playtestAutoApproveBannerVisible)
        area.removeFromTop (34);
    transportBar.setBounds (area.removeFromTop (56));
    workspaces.setBounds (area);
    placeAssistant();
}

} // namespace aurora::desktop
