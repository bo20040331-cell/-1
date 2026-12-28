// SPDX-License-Identifier: AGPL-3.0-only
#include "Workspaces.h"
#include "Theme.h"
#include <cmath>

namespace aurora::desktop
{
juce::String getWorkspaceName (Workspace w)
{
    switch (w)
    {
        case Workspace::arrange: return "Arrange";
        case Workspace::compose: return "Piano Roll";
        case Workspace::mix: return juce::String::fromUTF8 ("\xe6\xb7\xb7\xe9\x9f\xb3\xe5\x99\xa8");
        case Workspace::aiStudio: return "AI Studio";
    }
    return {};
}

WorkspaceTabs::WorkspaceTabs()
{
    resizeHandle = std::make_unique<PanelResizeHandle>();
    resizeHandle->onDrag = [this] (int h)
    {
        stopTimer();
        panelHeight = targetHeight = savedHeight = juce::jlimit (120, juce::jmax (120, getHeight() - 180), h);
        resizeHandle->height = savedHeight;
        resized(); repaint();
    };
    addAndMakeVisible (*resizeHandle);
    tabs.setTabBarDepth (32);
    tabs.setOutline (0);
    arrangeView = new ArrangeView();
    tabs.addTab ("Arrange", theme::panel, arrangeView, true);
    aiStudio = new AIStudioView();
    auto assistant = std::make_unique<AssistantPanel>();
    assistantPanel = assistant.get();
    aiStudio->setSettingsPanel (std::move (assistant));
    tabs.addTab ("Jam", theme::panel, nullptr, false);   // opens the improvisation studio over everything
    tabs.onJam = [this] { if (onJam) onJam(); };
    tabs.addTab ("AI Studio", theme::panel, aiStudio, true);
    pianoRoll = new PianoRollView();
    mixView = new MixView();
    addAndMakeVisible (*mixView);
    addAndMakeVisible (*pianoRoll);
    mixView->setVisible (false);
    pianoRoll->setVisible (false);
    addAndMakeVisible (tabs);
    addAndMakeVisible (mixerTab);
    addAndMakeVisible (pianoTab);
    for (auto* button : { &mixerTab, &pianoTab })
    {
        button->setClickingTogglesState (false);
        button->setColour (juce::TextButton::buttonColourId, theme::button);
        button->setColour (juce::TextButton::buttonOnColourId, theme::wine);
        button->setColour (juce::TextButton::textColourOffId, theme::text);
        button->setColour (juce::TextButton::textColourOnId, theme::text);
    }
    mixerTab.onClick = [this] { showMixer(); };
    pianoTab.onClick = [this] { showPianoRoll(); };
    setPanelHeight (0);
}

/** Jam is a door, not a page: the tab that was open stays open behind it. */
void WorkspaceTabs::Tabs::currentTabChanged (int index, const juce::String&)
{
    if (index != jamTab)
    {
        last = index;
        return;
    }
    setCurrentTabIndex (last, false);
    if (onJam)
        onJam();
}

void WorkspaceTabs::showWorkspace (Workspace w)
{
    if (w == Workspace::mix) { showMixer(); return; }
    if (w == Workspace::compose) { showPianoRoll(); return; }
    setPanelHeight (0);
    tabs.setCurrentTabIndex (w == Workspace::aiStudio ? studioTab : 0, true);
    if (onWorkspaceChanged) onWorkspaceChanged (w);
}
Workspace WorkspaceTabs::getCurrentWorkspace() const
{
    return targetHeight > 0 ? (mixView->isVisible() ? Workspace::mix : Workspace::compose)
                           : (tabs.getCurrentTabIndex() == studioTab ? Workspace::aiStudio : Workspace::arrange);
}
void WorkspaceTabs::showMixer() { tabs.setCurrentTabIndex (0, true); mixerTab.setToggleState (true, juce::dontSendNotification); pianoTab.setToggleState (false, juce::dontSendNotification); mixView->setVisible (true); pianoRoll->setVisible (false); setPanelHeight (savedHeight); if (onWorkspaceChanged) onWorkspaceChanged (Workspace::mix); }
void WorkspaceTabs::showPianoRoll() { tabs.setCurrentTabIndex (0, true); mixerTab.setToggleState (false, juce::dontSendNotification); pianoTab.setToggleState (true, juce::dontSendNotification); mixView->setVisible (false); pianoRoll->setVisible (true); setPanelHeight (savedHeight); if (onWorkspaceChanged) onWorkspaceChanged (Workspace::compose); }
void WorkspaceTabs::toggleMixer()
{
    if (targetHeight > 0 && mixView->isVisible())
    {
        setPanelHeight (0);
        if (onWorkspaceChanged) onWorkspaceChanged (Workspace::arrange);
    }
    else showMixer();
}
void WorkspaceTabs::setPanelHeight (int h)
{
    if (h > 0 && getHeight() == 0) { savedHeight = h; return; }
    targetHeight = juce::jlimit (0, juce::jmax (0, getHeight() - 180), h);
    if (targetHeight > 0) savedHeight = targetHeight;
    if (targetHeight != panelHeight) startTimerHz (60);
    repaint();
}
void WorkspaceTabs::timerCallback()
{
    const auto delta = targetHeight - panelHeight;
    if (std::abs (delta) <= 12) { panelHeight = targetHeight; stopTimer(); }
    else panelHeight += delta / 3;
    resized();
}
void WorkspaceTabs::paint (juce::Graphics& g)
{
    if (panelHeight > 0)
    {
        const int y = getHeight() - panelHeight;
        g.setColour (theme::wineSoft);
        g.fillRect (0, y, getWidth(), 1);
        g.setColour (theme::outline);
        g.fillRect (0, y + 1, getWidth(), 1);
    }
}
void WorkspaceTabs::resized()
{
    auto bounds = getLocalBounds();
    const int shown = getShownPanelHeight();
    tabs.setBounds (bounds.withBottom (bounds.getBottom() - shown));
    if (shown > 0)
    {
        auto dock = bounds.removeFromBottom (shown);
        resizeHandle->setBounds (dock.removeFromTop (5));
        resizeHandle->height = savedHeight;
        auto header = dock.removeFromTop (28);
        mixerTab.setBounds (header.removeFromLeft (110).reduced (2));
        pianoTab.setBounds (header.removeFromLeft (120).reduced (2));
        mixView->setBounds (dock);
        pianoRoll->setBounds (dock);
    }
    else { resizeHandle->setBounds ({ }); mixView->setBounds ({ }); pianoRoll->setBounds ({ }); mixerTab.setBounds ({ }); pianoTab.setBounds ({ }); }
    if (onLayoutChanged) onLayoutChanged();
}
void WorkspaceTabs::mouseDown (const juce::MouseEvent& e)
{
    if (panelHeight > 0 && e.y >= getHeight() - panelHeight - 4 && e.y <= getHeight() - panelHeight + 4)
    { dragging = true; dragStartHeight = panelHeight; setMouseCursor (juce::MouseCursor::UpDownResizeCursor); }
}
void WorkspaceTabs::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging) { stopTimer(); panelHeight = juce::jlimit (120, getHeight() - 180, dragStartHeight - e.getDistanceFromDragStartY()); targetHeight = panelHeight; savedHeight = panelHeight; resized(); repaint(); }
}
void WorkspaceTabs::mouseUp (const juce::MouseEvent&) { dragging = false; setMouseCursor (juce::MouseCursor::NormalCursor); }
}
