// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <functional>

namespace aurora::desktop
{

/** The four product workspaces. All of them show the same project. */
enum class Workspace { arrange, compose, mix, aiStudio };

inline constexpr std::array<Workspace, 4> allWorkspaces { Workspace::arrange, Workspace::compose,
                                                          Workspace::mix, Workspace::aiStudio };

juce::String getWorkspaceName (Workspace);

/** Tabs for the four workspaces. Each tab shows what it is for and which
    milestone fills it; real content arrives in M2–M6. */
class WorkspaceTabs final : public juce::TabbedComponent
{
public:
    WorkspaceTabs();

    void showWorkspace (Workspace);
    Workspace getCurrentWorkspace() const;

    std::function<void (Workspace)> onWorkspaceChanged;

private:
    void currentTabChanged (int newIndex, const juce::String&) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WorkspaceTabs)
};

} // namespace aurora::desktop
