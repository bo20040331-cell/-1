// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

namespace aurora::desktop
{

/** Experimental: count in four beats on the guitar, then live drums play along.
    Closing the window stops the drums. Nothing here changes the project. */
class JamWindow final : public juce::DocumentWindow
{
public:
    JamWindow (juce::AudioDeviceManager&, juce::Component* centreAround);
    ~JamWindow() override;

    void closeButtonPressed() override;

    /** What the Start / Stop button does. False if it could not start. */
    bool startOrStop();
    bool isJamming() const;

private:
    class Content;
};

} // namespace aurora::desktop
