// SPDX-License-Identifier: AGPL-3.0-only
#include "EngineHost.h"

namespace aurora::desktop
{

EngineHost::EngineHost()
    : engine (std::make_unique<tracktion::Engine> ("AURORA"))
{
}

EngineHost::~EngineHost() = default;

juce::String EngineHost::describeAudioDevice() const
{
    auto* device = engine->getDeviceManager().deviceManager.getCurrentAudioDevice();

    if (device == nullptr)
        return "No audio device";

    return device->getName()
         + " @ " + juce::String (juce::roundToInt (device->getCurrentSampleRate())) + " Hz"
         + " / " + juce::String (device->getCurrentBufferSizeSamples());
}

} // namespace aurora::desktop
