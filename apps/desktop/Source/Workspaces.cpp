// SPDX-License-Identifier: AGPL-3.0-only
#include "Workspaces.h"

#include "Theme.h"

namespace aurora::desktop
{

juce::String getWorkspaceName (Workspace w)
{
    switch (w)
    {
        case Workspace::arrange:  return "Arrange";
        case Workspace::compose:  return "Compose";
        case Workspace::mix:      return "Mix";
        case Workspace::aiStudio: return "AI Studio";
    }
    return {};
}

WorkspaceTabs::WorkspaceTabs()
    : TabbedComponent (juce::TabbedButtonBar::TabsAtTop)
{
    setTabBarDepth (32);
    setOutline (0);

    for (auto w : allWorkspaces)
    {
        if (w == Workspace::arrange)
        {
            arrangeView = new ArrangeView();
            addTab (getWorkspaceName (w), theme::panel, arrangeView, true);
        }
        else if (w == Workspace::mix)
        {
            mixView = new MixView();
            addTab (getWorkspaceName (w), theme::panel, mixView, true);
        }
        else if (w == Workspace::compose)
        {
            pianoRoll = new PianoRollView();
            addTab (getWorkspaceName (w), theme::panel, pianoRoll, true);
        }
        else
        {
            // AI Studio: M5's analysis on top, the assistant (M6b) below.
            aiStudio = new AIStudioView();
            auto panel = std::make_unique<AssistantPanel>();
            assistantPanel = panel.get();
            aiStudio->setAssistantPanel (std::move (panel));
            addTab (getWorkspaceName (w), theme::panel, aiStudio, true);
        }
    }

    setCurrentTabIndex (0, false);
}

void WorkspaceTabs::showWorkspace (Workspace w)
{
    setCurrentTabIndex ((int) w);
}

Workspace WorkspaceTabs::getCurrentWorkspace() const
{
    return allWorkspaces[(size_t) juce::jlimit (0, (int) allWorkspaces.size() - 1, getCurrentTabIndex())];
}

void WorkspaceTabs::currentTabChanged (int, const juce::String&)
{
    if (onWorkspaceChanged)
        onWorkspaceChanged (getCurrentWorkspace());
}

} // namespace aurora::desktop
