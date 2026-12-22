// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/JamSession.h"

namespace aurora::engine
{

JamSession::JamSession (juce::AudioDeviceManager& manager) : devices (manager) {}

JamSession::~JamSession()
{
    stop();
}

core::Result JamSession::start (const BrainFactory& makeBrain, int inputChannel)
{
    stop();

    auto* device = devices.getCurrentAudioDevice();
    if (device == nullptr || ! device->isPlaying())
        return core::Result::fail ("No audio device is running. Choose one in File > Audio Settings");
    if (! juce::isPositiveAndBelow (inputChannel, device->getActiveInputChannels().countNumberOfSetBits()))
        return core::Result::fail ("That input is not turned on. Turn it on in File > Audio Settings");

    const double rate = device->getCurrentSampleRate();
    deviceDelay = (device->getInputLatencyInSamples() + device->getOutputLatencyInSamples()) / rate;

    auto brain = makeBrain (rate);
    if (brain == nullptr)
        return core::Result::fail ("The brain could not be started");

    channel = inputChannel;
    timesStarted = 0;
    deviceChanged = false;
    body = std::make_unique<jam::JamBody> (std::move (brain), jam::JamBody::Settings { rate, deviceDelay + userDelay });
    body->setDrumGain (drumGain);
    devices.addAudioCallback (this);
    return core::Result::ok();
}

void JamSession::stop()
{
    devices.removeAudioCallback (this);   // returns only when the callback is not running any more
    body.reset();
}

void JamSession::tap()
{
    if (isRunning())
        body->tap();
}

void JamSession::setUserDelay (double seconds)
{
    userDelay = seconds;
    if (body != nullptr)
        body->setLatency (deviceDelay + userDelay);
}

void JamSession::setDrumGain (float gain)
{
    drumGain = gain;
    if (body != nullptr)
        body->setDrumGain (gain);
}

jam::JamBody::Status JamSession::getStatus()
{
    return body != nullptr ? body->getStatus() : jam::JamBody::Status {};
}

//==============================================================================
void JamSession::audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs,
                                                   float* const* outputs, int numOutputs, int numSamples,
                                                   const juce::AudioIODeviceCallbackContext&)
{
    for (int i = 0; i < numOutputs; ++i)
        if (outputs[i] != nullptr)
            juce::FloatVectorOperations::clear (outputs[i], numSamples);

    if (! deviceChanged.load (std::memory_order_relaxed))
        body->audioBlock (channel < numInputs ? inputs[channel] : nullptr, outputs, juce::jmin (2, numOutputs), numSamples);
}

void JamSession::audioDeviceAboutToStart (juce::AudioIODevice*)
{
    // Called once by addAudioCallback(). A second time means that the device was
    // restarted, perhaps with another sample rate: the user starts again.
    if (++timesStarted > 1)
        deviceChanged = true;
}

void JamSession::audioDeviceStopped()                       { deviceChanged = true; }
void JamSession::audioDeviceError (const juce::String&)     { deviceChanged = true; }

} // namespace aurora::engine
