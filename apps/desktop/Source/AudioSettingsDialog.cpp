// SPDX-License-Identifier: AGPL-3.0-only
#include "AudioSettingsDialog.h"

#include "Theme.h"

namespace aurora::desktop
{

namespace
{
    class AudioSettingsContent final : public juce::Component
    {
    public:
        AudioSettingsContent (juce::AudioDeviceManager& manager, engine::MetronomeSettings initial,
                              std::function<void (engine::MetronomeSettings)> changed)
            : selector (manager, 0, 2, 1, 2, false, false, true, false), settings (initial), onChanged (std::move (changed))
        {
            addAndMakeVisible (selector);
            selector.setSize (520, 430);
            gainLabel.setText ("Metronome level", juce::dontSendNotification);
            gainLabel.setColour (juce::Label::textColourId, theme::text);
            addAndMakeVisible (gainLabel);
            gain.setRange (engine::minimumMetronomeGainDb, engine::maximumMetronomeGainDb, 0.1);
            gain.setValue (settings.gainDb, juce::dontSendNotification);
            gain.setTextValueSuffix (" dB");
            gain.setTooltip ("Tracktion click level: -13.98 to 0 dB");
            gain.onValueChange = [this]
            {
                settings.gainDb = (float) gain.getValue();
                if (onChanged) onChanged (settings);
            };
            addAndMakeVisible (gain);
            recordingOnly.setButtonText ("Only during recording");
            recordingOnly.setToggleState (settings.recordingOnly, juce::dontSendNotification);
            recordingOnly.onClick = [this]
            {
                settings.recordingOnly = recordingOnly.getToggleState();
                if (onChanged) onChanged (settings);
            };
            addAndMakeVisible (recordingOnly);
            countIn.setButtonText ("One bar count-in before recording");
            countIn.setToggleState (settings.countInOneBar, juce::dontSendNotification);
            countIn.onClick = [this]
            {
                settings.countInOneBar = countIn.getToggleState();
                if (onChanged) onChanged (settings);
            };
            addAndMakeVisible (countIn);
        }

        void resized() override
        {
            auto area = getLocalBounds().reduced (8);
            selector.setBounds (area.removeFromTop (430));
            area.removeFromTop (6);
            gainLabel.setBounds (area.removeFromTop (24));
            gain.setBounds (area.removeFromTop (34));
            recordingOnly.setBounds (area.removeFromTop (26));
            countIn.setBounds (area.removeFromTop (26));
        }

    private:
        juce::AudioDeviceSelectorComponent selector;
        juce::Label gainLabel;
        juce::Slider gain { juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight };
        juce::ToggleButton recordingOnly, countIn;
        engine::MetronomeSettings settings;
        std::function<void (engine::MetronomeSettings)> onChanged;
    };
}

void showAudioSettings (juce::AudioDeviceManager& deviceManager, engine::MetronomeSettings settings,
                        std::function<void (engine::MetronomeSettings)> onChanged, juce::Component* centreAround)
{
    auto content = std::make_unique<AudioSettingsContent> (deviceManager, settings, std::move (onChanged));
    content->setSize (520, 552);

    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Audio Settings";
    options.dialogBackgroundColour = theme::panel;
    options.content.setOwned (content.release());
    options.componentToCentreAround = centreAround;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.launchAsync();
}

} // namespace aurora::desktop
