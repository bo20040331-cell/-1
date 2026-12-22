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
    addAndMakeVisible (orb);
    addAndMakeVisible (homeOrb);
    addAndMakeVisible (homeNew); addAndMakeVisible (homeOpen); addAndMakeVisible (homeRecent); addAndMakeVisible (homeSettings);
    homeNew.setColour (juce::TextButton::buttonColourId, theme::controlStrip);
    homeNew.setColour (juce::TextButton::textColourOffId, theme::wineSoft);
    homeOpen.setColour (juce::TextButton::buttonColourId, theme::controlStrip);
    homeOpen.setColour (juce::TextButton::textColourOffId, theme::dimText);
    homeRecent.setColour (juce::TextButton::buttonColourId, theme::controlStrip);
    homeRecent.setColour (juce::TextButton::textColourOffId, theme::dimText);
    homeSettings.setColour (juce::TextButton::buttonColourId, theme::controlStrip);
    homeSettings.setColour (juce::TextButton::textColourOffId, theme::orbLavender);
    homeNew.onClick = [this] { if (onHomeNew) onHomeNew(); showHomeScreen (false); };
    homeOpen.onClick = [this] { if (onHomeOpen) onHomeOpen(); };
    homeSettings.onClick = [this]
    {
        juce::PopupMenu menu;
        const auto* app = juce::JUCEApplication::getInstance();
        menu.addItem (1, "AURORA " + (app != nullptr ? app->getApplicationVersion() : juce::String()), false);
        menu.addSeparator(); menu.addItem (2, "音訊設定");
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&homeSettings), [this] (int id)
        { if (id == 2 && onHomeSettings) onHomeSettings(); });
    };
    homeRecent.onClick = [this]
    {
        juce::PopupMenu menu;
        for (int i = 0; i < recentPaths.size() && i < 3; ++i) menu.addItem (i + 1, juce::File (recentPaths[i]).getFileName());
        if (recentPaths.isEmpty()) menu.addItem (1, "尚無最近專案", false);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&homeRecent), [this] (int id)
        { if (id > 0 && id <= recentPaths.size() && onHomeRecent) onHomeRecent (juce::File (recentPaths[id - 1])); });
    };
    orb.setBounds (getWidth() - 112, getHeight() - 112, 88, 88);
    orb.addMouseListener (this, false);
    addAndMakeVisible (assistantPopup);
    assistantPopup.setVisible (false);
    transportBar.onAssistantOrbClicked = [this] { orbHidden = false; resized(); };
    startTimerHz (8);
    setWantsKeyboardFocus (true);
    setSize (1280, 800);
}

void MainComponent::showHomeScreen (bool visible) { homeVisible = visible; resized(); repaint(); }
void MainComponent::setBrainConnected (bool connected) { brainConnected = connected; repaint(); }
void MainComponent::setBodyState (ParticleOrb::State stateNow, float levelNow, double beatNow, bool playingNow, bool connectedNow)
{
    bodyOrbState = stateNow; bodyLevel = levelNow; bodyBeat = beatNow; bodyPlaying = playingNow; bodyConnected = connectedNow;
    brainConnected = connectedNow;
    if (bodyConnected)
    {
        orb.setState (bodyOrbState); homeOrb.setState (bodyOrbState);
        orb.setLevel (bodyLevel); homeOrb.setLevel (bodyLevel);
        orb.setBeat (bodyBeat, bodyPlaying); homeOrb.setBeat (bodyBeat, bodyPlaying);
    }
    repaint();
}
void MainComponent::setRecentProjects (const juce::StringArray& paths) { recentPaths = paths; }

void MainComponent::mouseUp (const juce::MouseEvent& event)
{
    if (event.eventComponent == &orb && event.mouseWasClicked())
    {
        assistantPopup.setBounds (getWidth() - 350, getHeight() - 470, 330, 340);
        assistantPopup.setVisible (true);
        assistantPopup.toFront (false);
    }
}

void MainComponent::mouseDown (const juce::MouseEvent& event)
{
    if (event.eventComponent == &orb && event.mods.isRightButtonDown())
    { orbHidden = true; assistantPopup.setVisible (false); resized(); }
}

void MainComponent::timerCallback()
{
    if (bodyConnected) return;
    const auto& panel = workspaces.getAssistantPanel();
    orb.setState (panel.isThinking() ? ParticleOrb::State::think
                 : transportBar.isShowingRecording() ? ParticleOrb::State::listen
                 : transportBar.getPositionText() != "0:00.000" ? ParticleOrb::State::play : ParticleOrb::State::rest);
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
    if (assistantPopup.isVisible())
    {
        const auto box = assistantPopup.getBounds().toFloat();
        g.setColour (theme::panelRaised.withAlpha (0.96f)); g.fillRoundedRectangle (box, 12.0f);
        g.setColour (theme::outline); g.drawRoundedRectangle (box, 12.0f, 1.0f);
        g.setColour (theme::text); g.setFont (juce::FontOptions (15.0f, juce::Font::bold));
        g.drawText ("AURORA AI", assistantPopup.getBounds().withHeight (34).reduced (14, 0), juce::Justification::centredLeft);
    }

    if (homeVisible)
    {
        const auto w = (float) getWidth(), h = (float) getHeight();
        juce::ColourGradient bg (theme::homeGlow, w * .5f, h * .42f, theme::homeEdge, 0, 0, true);
        bg.addColour (.58, theme::homeMid);
        g.setGradientFill (bg); g.fillAll();
        juce::Random random (0x41555242);
        g.setColour (theme::orbHighlight.withAlpha (.22f));
        for (int i = 0; i < 70; ++i) { auto x = random.nextFloat() * w, y = random.nextFloat() * h; g.fillEllipse (x, y, 1.0f, 1.0f); }
        g.setColour (brainConnected ? theme::wineSoft : theme::disabledText); g.fillEllipse (22, 23, 7, 7);
        g.setColour (theme::dimText); g.setFont (juce::FontOptions (12)); g.drawText (brainConnected ? "大腦：已連線" : "大腦：未連線", 36, 17, 110, 20, juce::Justification::left);
        const auto now = juce::Time::getCurrentTime();
        const auto greeting = now.getHours() < 11 ? "早安，今天想做什麼？" : now.getHours() < 18 ? "午安，今天想做什麼？" : "晚安，今天想做什麼？";
        g.setColour (theme::text); g.setFont (juce::FontOptions (52.0f));
        g.drawText (now.toString ("HH:mm"), 0, 55, getWidth(), 62, juce::Justification::centred);
        g.setColour (theme::dimText); g.setFont (juce::FontOptions (18)); g.drawText (greeting, 0, 120, getWidth(), 30, juce::Justification::centred);
        g.setColour (theme::dimText); g.setFont (juce::FontOptions (14)); g.drawText ("我在。", 0, (int) (h * .78f), getWidth(), 24, juce::Justification::centred);
        auto dock = juce::Rectangle<float> ((w - juce::jmin (720.0f, w - 40.0f)) * .5f, h - 112.0f,
                                             juce::jmin (720.0f, w - 40.0f), 88.0f);
        juce::ColourGradient dockGradient (theme::controlStrip, dock.getX(), dock.getY(), theme::homeMid, dock.getX(), dock.getBottom(), false);
        g.setGradientFill (dockGradient); g.fillRoundedRectangle (dock, 18.0f);
        return;
    }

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

    g.setColour (statusIsError ? theme::error : theme::text);
    g.drawText (statusMessage, text.removeFromRight (text.getWidth() / 2), juce::Justification::centredRight, true);

    g.setColour (theme::dimText);
    g.drawText (buildStatus, text, juce::Justification::centredLeft, true);
}

void MainComponent::resized()
{
    if (homeVisible)
    {
        workspaces.setVisible (false); transportBar.setVisible (false); orb.setVisible (false); homeOrb.setVisible (true);
        const int dockW = juce::jmin (720, getWidth() - 40), dockY = getHeight() - 108;
        const int bw = dockW / 4;
        homeNew.setVisible (true); homeOpen.setVisible (true); homeRecent.setVisible (true); homeSettings.setVisible (true);
        homeNew.setBounds ((getWidth() - dockW) / 2, dockY, bw, 78); homeOpen.setBounds ((getWidth() - dockW) / 2 + bw, dockY, bw, 78);
        homeRecent.setBounds ((getWidth() - dockW) / 2 + bw * 2, dockY, bw, 78); homeSettings.setBounds ((getWidth() - dockW) / 2 + bw * 3, dockY, bw, 78);
        const int orbSize = juce::jmin (getHeight() * 54 / 100, getWidth() * 46 / 100);
        homeOrb.setBounds ((getWidth() - orbSize) / 2, (int) (getHeight() * .47f) - orbSize / 2, orbSize, orbSize);
        return;
    }
    homeOrb.setVisible (false); workspaces.setVisible (true); transportBar.setVisible (true); orb.setVisible (! orbHidden);
    homeNew.setVisible (false); homeOpen.setVisible (false); homeRecent.setVisible (false); homeSettings.setVisible (false);
    auto area = getLocalBounds();
    statusBarArea = area.removeFromBottom (26);
    if (playtestAutoApproveBannerVisible)
        area.removeFromTop (34);
    transportBar.setBounds (area.removeFromTop (56));
    workspaces.setBounds (area);
    orb.setBounds (getWidth() - 106, getHeight() - 106, 84, 84);
    if (assistantPopup.isVisible()) assistantPopup.setBounds (getWidth() - 350, getHeight() - 470, 330, 340);
}

} // namespace aurora::desktop
