// SPDX-License-Identifier: AGPL-3.0-only
#include "aurora/engine/testing/HostedAudio.h"

#include "EngineHostImpl.h"

#include <tracktion_engine/tracktion_engine.h>

namespace aurora::engine::testing
{

HostedAudio::HostedAudio (EngineHost& h, double rate, int block, int numInputs)
    : host (h), sampleRate (rate), blockSize (block)
{
    auto& dm = EngineHostAccess::getEngine (host).getDeviceManager();
    auto& audioIO = dm.getHostedAudioDeviceInterface();

    tracktion::HostedAudioDeviceInterface::Parameters params;
    params.sampleRate = rate;
    params.blockSize = block;
    params.inputChannels = numInputs;
    params.outputChannels = 2;

    audioIO.initialise (params);
    audioIO.prepareToPlay (rate, block);
    dm.dispatchPendingUpdates();
}

HostedAudio::~HostedAudio()
{
    auto& dm = EngineHostAccess::getEngine (host).getDeviceManager();
    dm.closeDevices();
    dm.removeHostedAudioDeviceInterface();
    dm.deviceManager.closeAudioDevice();
}

void HostedAudio::process (juce::AudioBuffer<float>& buffer)
{
    juce::MidiBuffer midi;
    process (buffer, midi);
}

void HostedAudio::process (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    EngineHostAccess::getEngine (host).getDeviceManager().getHostedAudioDeviceInterface().processBlock (buffer, midi);
}

} // namespace aurora::engine::testing
