// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/core/Result.h"
#include "aurora/jam/JamBody.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <functional>
#include <memory>

namespace aurora::engine
{

/** Connects the live jam (aurora::jam::JamBody) to the audio device, next to
    Tracktion's own playback and recording, which it does not touch.
    It never changes the project. Message thread only. */
class JamSession final : private juce::AudioIODeviceCallback
{
public:
    using BrainFactory = std::function<std::unique_ptr<jam::BeatSource> (double sampleRate)>;

    explicit JamSession (juce::AudioDeviceManager&);
    ~JamSession() override;

    /** Starts listening for the count-in. `inputChannel` counts the device's enabled inputs from 0. */
    core::Result start (const BrainFactory&, int inputChannel);
    void stop();

    /** False after stop(), and as soon as the audio device stops or changes. */
    bool isRunning() const noexcept   { return body != nullptr && ! deviceChanged.load(); }

    void tap();
    void setUserDelay (double seconds);   ///< added to the delay the device reports
    void setDrumGain (float);
    double getDeviceDelay() const noexcept   { return deviceDelay; }
    jam::JamBody::Status getStatus();

private:
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;
    void audioDeviceError (const juce::String&) override;

    juce::AudioDeviceManager& devices;
    std::unique_ptr<jam::JamBody> body;
    std::atomic<bool> deviceChanged { false };
    int channel = 0, timesStarted = 0;
    double deviceDelay = 0.0, userDelay = 0.0;
    float drumGain = 0.8f;
};

} // namespace aurora::engine
