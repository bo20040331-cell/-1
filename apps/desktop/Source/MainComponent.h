// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace aurora::desktop
{

/** M0a main view: an empty dark workspace with the AURORA title and a
    status bar. Transport bar, workspaces and menus arrive in M0b. */
class MainComponent final : public juce::Component
{
public:
    explicit MainComponent (juce::String statusText);

    void paint (juce::Graphics&) override;
    void resized() override;

    const juce::String& getStatusText() const noexcept { return statusText; }

private:
    juce::String statusText;
    juce::Rectangle<int> statusBarArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainComponent)
};

} // namespace aurora::desktop
