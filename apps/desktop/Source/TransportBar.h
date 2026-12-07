// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace aurora::desktop
{

/** Play/Stop, playback position, tempo (double-click to edit) and time signature.

    Pure view: it shows what it is told and reports user intent through
    the callbacks. It never changes the project itself. */
class TransportBar final : public juce::Component
{
public:
    TransportBar();

    std::function<void()> onPlayStopClicked;
    /** Raw text the user typed into the tempo field. */
    std::function<void (const juce::String&)> onTempoEdited;

    void setPlaying (bool);
    void setTempoText (const juce::String& bpmText);
    void setTimeSignatureText (const juce::String&);
    /** e.g. "0:12.345" */
    void setPositionText (const juce::String&);
    const juce::String getPositionText() const   { return positionValue.getText(); }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    juce::TextButton playStopButton { "Play" };
    juce::Label tempoCaption { {}, "BPM" }, tempoValue, timeSigCaption { {}, "TIME" }, timeSigValue, positionValue;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransportBar)
};

} // namespace aurora::desktop
