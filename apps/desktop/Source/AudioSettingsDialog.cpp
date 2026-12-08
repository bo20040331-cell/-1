// SPDX-License-Identifier: AGPL-3.0-only
#include "AudioSettingsDialog.h"

#include "Theme.h"

namespace aurora::desktop
{

void showAudioSettings (juce::AudioDeviceManager& deviceManager, juce::Component* centreAround)
{
    // Inputs are for recording (Transport > Record); each enabled input or
    // stereo pair appears in Transport > Recording Input.
    auto selector = std::make_unique<juce::AudioDeviceSelectorComponent> (deviceManager,
                                                                         0, 2,      // audio inputs
                                                                         1, 2,      // audio outputs
                                                                         false,     // MIDI inputs
                                                                         false,     // MIDI output
                                                                         true,      // stereo pairs
                                                                         false);    // advanced options
    selector->setSize (520, 460);

    juce::DialogWindow::LaunchOptions options;
    options.dialogTitle = "Audio Settings";
    options.dialogBackgroundColour = theme::panel;
    options.content.setOwned (selector.release());
    options.componentToCentreAround = centreAround;
    options.escapeKeyTriggersCloseButton = true;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.launchAsync();
}

} // namespace aurora::desktop
