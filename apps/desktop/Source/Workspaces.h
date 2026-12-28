// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "AIStudioView.h"
#include "ArrangeView.h"
#include "AssistantPanel.h"
#include "PianoRollView.h"
#include "MixView.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <array>
#include <functional>
#include <memory>

namespace aurora::desktop
{
class PanelResizeHandle final : public juce::Component
{
public:
    std::function<void (int)> onDrag;
    void mouseDown (const juce::MouseEvent&) override { startHeight = height; }
    void mouseDrag (const juce::MouseEvent& e) override { if (onDrag) onDrag (startHeight - e.getDistanceFromDragStartY()); }
    int height = 300;
private:
    int startHeight = 300;
};
enum class Workspace { arrange, compose, mix, aiStudio };
inline constexpr std::array<Workspace, 2> allWorkspaces { Workspace::arrange, Workspace::aiStudio };
juce::String getWorkspaceName (Workspace);

class WorkspaceTabs final : public juce::Component, private juce::Timer
{
public:
    WorkspaceTabs();
    void showWorkspace (Workspace);
    Workspace getCurrentWorkspace() const;
    void showMixer();
    void showPianoRoll();
    void toggleMixer();
    bool isBottomPanelVisible() const noexcept { return targetHeight > 0; }
    int getPanelHeight() const noexcept { return panelHeight; }
    /** The part of the bottom panel that shows right now, while it slides too. */
    int getShownPanelHeight() const noexcept { return juce::jmin (panelHeight, juce::jmax (0, getHeight() - 180)); }
    std::function<void()> onLayoutChanged;
    /** Ends the slide at once (the smoke test does not wait for it). */
    void finishSliding() { stopTimer(); panelHeight = targetHeight; resized(); }
    int getRememberedPanelHeight() const noexcept { return savedHeight; }
    void setRememberedPanelHeight (int h) noexcept { savedHeight = juce::jlimit (120, 900, h); }
    void setPanelHeight (int);
    std::function<void (Workspace)> onWorkspaceChanged;
    /** The Jam tab was clicked. The studio covers everything, so it is not a page here. */
    std::function<void()> onJam;
    /** What a click on the Jam tab does (for the self-checks). */
    void pressJamTab() { tabs.setCurrentTabIndex (jamTab, true); }
    juce::StringArray getTabNames() const { return tabs.getTabNames(); }
    ArrangeView& getArrangeView() noexcept { return *arrangeView; }
    PianoRollView& getPianoRoll() noexcept { return *pianoRoll; }
    MixView& getMixView() noexcept { return *mixView; }
    AIStudioView& getAIStudio() noexcept { return *aiStudio; }
    AssistantPanel& getAssistantPanel() noexcept { return *assistantPanel; }
    void resized() override;
    void paint (juce::Graphics&) override;
private:
    void timerCallback() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    static constexpr int jamTab = 1, studioTab = 2;
    struct Tabs final : juce::TabbedComponent
    {
        Tabs() : juce::TabbedComponent (juce::TabbedButtonBar::TabsAtTop) {}
        void currentTabChanged (int, const juce::String&) override;
        std::function<void()> onJam;
        int last = 0;
    };
    Tabs tabs;
    ArrangeView* arrangeView = nullptr;
    PianoRollView* pianoRoll = nullptr;
    MixView* mixView = nullptr;
    AIStudioView* aiStudio = nullptr;
    AssistantPanel* assistantPanel = nullptr;
    juce::TextButton mixerTab { juce::String::fromUTF8 ("混音器") };
    juce::TextButton pianoTab { juce::String::fromUTF8 ("钢琴卷帘") };
    std::unique_ptr<PanelResizeHandle> resizeHandle;
    int panelHeight = 0, targetHeight = 0, savedHeight = 300, dragStartHeight = 0;
    bool dragging = false;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WorkspaceTabs)
};
}
