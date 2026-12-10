// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "ArrangeView.h"
#include "PianoRollView.h"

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

/** Tabs for the four workspaces. Arrange holds the multitrack timeline (M2),
    Compose the piano roll (M3); the others show what they are for and which
    milestone fills them (M4–M6). */
class WorkspaceTabs final : public juce::TabbedComponent
{
public:
    WorkspaceTabs();

    void showWorkspace (Workspace);
    Workspace getCurrentWorkspace() const;

    std::function<void (Workspace)> onWorkspaceChanged;

    ArrangeView& getArrangeView() noexcept   { return *arrangeView; }
    PianoRollView& getPianoRoll() noexcept   { return *pianoRoll; }

private:
    void currentTabChanged (int newIndex, const juce::String&) override;

    ArrangeView* arrangeView = nullptr;   // owned by the tab
    PianoRollView* pianoRoll = nullptr;   // owned by the tab

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WorkspaceTabs)
};

} // namespace aurora::desktop
