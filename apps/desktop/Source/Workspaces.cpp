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
            case Workspace::arrange:  return { "Recording, audio clip editing, multitrack timeline", "File > Import Audio adds a clip. Timeline arrives in M2" };
            case Workspace::compose:  return { "MIDI, piano roll, notes and composition",           "Piano roll arrives in M3" };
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

        void setLines (const juce::StringArray& newLines)
        {
            lines = newLines;
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            g.fillAll (theme::background);
            const auto info = getInfo (workspace);

            if (! lines.isEmpty())
            {
                paintLines (g, info);
                return;
            }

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
        /** Simple list of the project's clips (temporary, until the M2 timeline). */
        void paintLines (juce::Graphics& g, const WorkspaceInfo& info)
        {
            auto area = getLocalBounds().reduced (24, 16);

            g.setColour (theme::text);
            g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
            g.drawText (getWorkspaceName (workspace) + "  (" + juce::String (lines.size())
                            + (lines.size() == 1 ? " clip)" : " clips)"),
                        area.removeFromTop (30), juce::Justification::centredLeft);

            g.setFont (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 14.0f, juce::Font::plain));
            for (const auto& line : lines)
            {
                if (area.getHeight() < 22)
                    break;
                auto row = area.removeFromTop (26).reduced (0, 2);
                g.setColour (theme::panel);
                g.fillRoundedRectangle (row.toFloat(), 4.0f);
                g.setColour (theme::text);
                g.drawText (line, row.reduced (10, 0), juce::Justification::centredLeft);
            }

            g.setColour (theme::accent);
            g.setFont (juce::FontOptions (13.0f));
            g.drawText (info.milestone, getLocalBounds().reduced (24, 12).removeFromBottom (20), juce::Justification::centredLeft);
        }

        Workspace workspace;
        juce::StringArray lines;
    };
}

WorkspaceTabs::WorkspaceTabs()
    : TabbedComponent (juce::TabbedButtonBar::TabsAtTop)
{
    setTabBarDepth (32);
    setOutline (0);

    for (auto w : allWorkspaces)
        addTab (getWorkspaceName (w), theme::panel, new WorkspacePage (w), true);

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

void WorkspaceTabs::setArrangeClipLines (const juce::StringArray& lines)
{
    if (lines == arrangeClipLines)
        return;

    arrangeClipLines = lines;
    if (auto* page = dynamic_cast<WorkspacePage*> (getTabContentComponent ((int) Workspace::arrange)))
        page->setLines (lines);
}

void WorkspaceTabs::currentTabChanged (int, const juce::String&)
{
    if (onWorkspaceChanged)
        onWorkspaceChanged (getCurrentWorkspace());
}

} // namespace aurora::desktop
