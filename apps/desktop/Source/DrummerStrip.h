// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace aurora::desktop
{
/** AI Studio's row for the drummer that follows a brain: on or off, which brain,
    and one press back to the built-in fake one. Only shows state; AppController
    decides. */
class DrummerStrip final : public juce::Component
{
public:
    struct State
    {
        bool enabled = false;
        bool external = false;           ///< listening to the external brain
        bool externalConnected = false;
        double bpm = 0.0;                ///< 0 while waiting for the first beat
        bool operator== (const State&) const = default;
    };

    DrummerStrip();

    void setState (const State&);
    /** Shown until the user presses something here. */
    void setNotice (const juce::String&);
    juce::String getStatusText() const   { return status.getText(); }

    std::function<void (bool)> onEnabled;
    std::function<void (bool external)> onSourceChosen;

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int height = 48;

private:
    void refresh();

    State state;
    juce::String notice;
    juce::ToggleButton toggle;
    juce::ComboBox source;
    juce::TextButton backButton;
    juce::Label status;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DrummerStrip)
};
} // namespace aurora::desktop
