// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/notebook/Notebook.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace aurora::desktop
{
/** The learning notebook: what was looked up, from when and where. Every note can be
    deleted, all of them too, and no more are written once it is switched off. */
class NotebookView final : public juce::Component,
                           private juce::ListBoxModel
{
public:
    /** The callbacks change the notebook and store it; the view reads it again afterwards. */
    struct Actions
    {
        std::function<void (int id)> remove;
        std::function<void()> clear;
        std::function<void (bool)> setOn;
    };
    NotebookView (const notebook::Notebook&, bool isOn, Actions);

    /** In a window of its own. */
    static void show (const notebook::Notebook&, bool isOn, Actions, juce::Component* centreAround);

    void resized() override;
    juce::ToggleButton& getOnButton() noexcept   { return on; }
    juce::TextButton& getClearButton() noexcept  { return clearAll; }
    juce::ListBox& getList() noexcept            { return list; }

private:
    struct Row;
    int getNumRows() override;
    void paintListBoxItem (int, juce::Graphics&, int, int, bool) override {}
    juce::Component* refreshComponentForRow (int, bool, juce::Component*) override;
    void refresh();

    const notebook::Notebook& book;
    Actions actions;
    juce::ToggleButton on;
    juce::TextButton clearAll;
    juce::ListBox list;
    juce::Label empty;
    bool sure = false;   ///< "delete all" was pressed once
};
} // namespace aurora::desktop
