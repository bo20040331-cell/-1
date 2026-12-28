// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace aurora::desktop
{

/** Play/Stop, playback position, tempo (double-click to edit), time signature
    and the master volume fader.

    Pure view: it shows what it is told and reports user intent through
    the callbacks. It never changes the project itself. */
class TransportBar final : public juce::Component
{
public:
    TransportBar();

    /** Back to the start screen (the big orb). */
    std::function<void()> onHomeClicked;
    std::function<void()> onPlayClicked;
    std::function<void()> onStopClicked;
    std::function<void()> onRecordClicked;
    std::function<void()> onMixerClicked;
    /** Raw text the user typed into the tempo field. */
    std::function<void (const juce::String&)> onTempoEdited;

    /** Master volume fader (dB). A drag is reported as start, values, end so the
        controller can make it one undo step. Changes that are not drags (typing
        into the box, double-click back to 0 dB, arrow keys) come as a value
        without start/end. */
    std::function<void()> onMasterVolumeDragStarted;
    std::function<void (float db)> onMasterVolumeChanged;
    std::function<void()> onMasterVolumeDragEnded;

    /** Shows the level without reporting it as a change. */
    void setMasterVolumeDb (float db);
    float getMasterVolumeDb() const              { return (float) masterVolume.getValue(); }
    juce::Slider& getMasterVolumeSlider() noexcept { return masterVolume; }

    void setPlaying (bool);
    std::function<void()> onAssistantOrbClicked;
    void setRecording (bool);
    void setMixerOpen (bool open) { mixerButton.setToggleState (open, juce::dontSendNotification); }
    bool isShowingMixerOpen() const              { return mixerButton.getToggleState(); }
    bool isShowingRecording() const              { return recordButton.getToggleState(); }
    void setTempoText (const juce::String& bpmText);
    void setTimeSignatureText (const juce::String&);
    /** e.g. "0:12.345" */
    void setPositionText (const juce::String&);
    const juce::String getPositionText() const   { return positionValue.getText(); }

    juce::Button& getHomeButton() noexcept       { return homeButton; }

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    static constexpr int homeWidth = 64;   // the button and the gap after it
    juce::TextButton homeButton { juce::String::fromUTF8 ("首页") };
    juce::TextButton stopButton { juce::String::fromUTF8 ("■") }, playButton { juce::String::fromUTF8 ("▶") },
                     recordButton { juce::String::fromUTF8 ("●") };
    juce::Label tempoCaption { {}, "BPM" }, tempoValue, timeSigCaption { {}, "TIME" }, timeSigValue, positionValue;
    juce::Label masterCaption { {}, "MASTER" };
    juce::TextButton assistantOrbButton { juce::String::fromUTF8 ("●") };
    juce::TextButton mixerButton { juce::String::fromUTF8 ("\xe6\xb7\xb7\xe9\x9f\xb3\xe5\x99\xa8") };
    juce::Slider masterVolume { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TransportBar)
};

} // namespace aurora::desktop
