// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

namespace aurora::desktop
{

/** Opens the non-modal "Audio Settings" window: output device, sample rate
    and buffer size. Changes apply immediately; whoever listens to the
    AudioDeviceManager (AppController) updates the status bar. */
void showAudioSettings (juce::AudioDeviceManager&, juce::Component* centreAround);

} // namespace aurora::desktop
