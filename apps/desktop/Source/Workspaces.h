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

namespace aurora::desktop
{

/** The four product workspaces. All of them show the same project. */
enum class Workspace { arrange, compose, mix, aiStudio };

inline constexpr std::array<Workspace, 4> allWorkspaces { Workspace::arrange, Workspace::compose,
                                                          Workspace::mix, Workspace::aiStudio };

juce::String getWorkspaceName (Workspace);

/** Tabs for the four workspaces. Arrange holds the multitrack timeline (M2),
    Compose the piano roll (M3), Mix the mixer (M4), AI Studio the music
    analysis (M5b) and the AI assistant (M6b). */
class WorkspaceTabs final : public juce::TabbedComponent
{
public:
    WorkspaceTabs();

    void showWorkspace (Workspace);
    Workspace getCurrentWorkspace() const;

    std::function<void (Workspace)> onWorkspaceChanged;

    ArrangeView& getArrangeView() noexcept   { return *arrangeView; }
    PianoRollView& getPianoRoll() noexcept   { return *pianoRoll; }
    MixView& getMixView() noexcept           { return *mixView; }
    AIStudioView& getAIStudio() noexcept     { return *aiStudio; }
    AssistantPanel& getAssistantPanel() noexcept { return *assistantPanel; }

private:
    void currentTabChanged (int newIndex, const juce::String&) override;

    ArrangeView* arrangeView = nullptr;   // owned by the tab
    PianoRollView* pianoRoll = nullptr;   // owned by the tab
    MixView* mixView = nullptr;           // owned by the tab
    AIStudioView* aiStudio = nullptr;     // owned by the tab
    AssistantPanel* assistantPanel = nullptr;   // owned by aiStudio

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (WorkspaceTabs)
};

} // namespace aurora::desktop
