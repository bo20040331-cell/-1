// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::desktop
{

class MainWindow final : public juce::DocumentWindow
{
public:
    MainWindow (const juce::String& title, std::unique_ptr<juce::Component> content);
    ~MainWindow() override;

    void closeButtonPressed() override;

private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
};

} // namespace aurora::desktop
