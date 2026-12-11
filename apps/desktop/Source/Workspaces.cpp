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

namespace
{
    struct WorkspaceInfo
    {
        const char* purpose;
        const char* milestone;
    };

    WorkspaceInfo getInfo (Workspace w)
    {
        switch (w)
        {
            case Workspace::arrange:  return { "Recording, audio clip editing, multitrack timeline", "" };
            case Workspace::compose:  return { "MIDI, piano roll, notes and composition",           "" };
            case Workspace::mix:      return { "Mixer, effects, routing and master output",         "Mixer arrives in M4" };
            case Workspace::aiStudio: return { "Music analysis, AI assistant, task previews",        "BPM / key analysis arrives in M5" };
        }
        return {};
    }

    /** Empty state of a workspace whose content is not built yet. */
    class WorkspacePage final : public juce::Component
    {
    public:
        explicit WorkspacePage (Workspace w) : workspace (w) {}

        void paint (juce::Graphics& g) override
        {
            g.fillAll (theme::background);
            const auto info = getInfo (workspace);
            auto area = getLocalBounds().withSizeKeepingCentre (getWidth(), 110);

            g.setColour (theme::text);
            g.setFont (juce::FontOptions (28.0f, juce::Font::bold));
            g.drawText (getWorkspaceName (workspace), area.removeFromTop (40), juce::Justification::centred);

            g.setColour (theme::dimText);
            g.setFont (juce::FontOptions (15.0f));
            g.drawText (info.purpose, area.removeFromTop (30), juce::Justification::centred);

            g.setColour (theme::accent);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText (info.milestone, area.removeFromTop (30), juce::Justification::centred);
        }

    private:
        Workspace workspace;
    };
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
            addTab (getWorkspaceName (w), theme::panel, new WorkspacePage (w), true);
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
