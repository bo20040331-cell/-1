// SPDX-License-Identifier: AGPL-3.0-only
#include "EngineHostImpl.h"

#include <tracktion_engine/tracktion_engine.h>

namespace aurora::engine
{

namespace
{
    /** Tracktion asks the UI to run long jobs (offline render, tempo detection)
        "with a progress bar"; the default does nothing. Until AURORA has a
        progress window, run the job (offline render: Export WAV, tests) to completion on
        the calling thread. Never called from the audio thread. */
    class AuroraUIBehaviour final : public tracktion::UIBehaviour
    {
    public:
        void runTaskWithProgressBar (tracktion::ThreadPoolJobWithProgress& job) override
        {
            while (job.runJob() == juce::ThreadPoolJob::jobNeedsRunningAgain)
            {
            }
        }
    };
}

struct EngineHost::Impl
{
    std::unique_ptr<tracktion::Engine> engine;
};

tracktion::Engine& EngineHostAccess::getEngine (EngineHost& host)
{
    return *host.getImpl().engine;
}

EngineHost::EngineHost()
    : impl (std::make_unique<Impl>())
{
    impl->engine = std::make_unique<tracktion::Engine> ("AURORA",
                                                        std::make_unique<AuroraUIBehaviour>(),
                                                        nullptr);   // nullptr: Tracktion's default EngineBehaviour
}

EngineHost::~EngineHost() = default;

juce::AudioDeviceManager& EngineHost::getAudioDeviceManager() noexcept
{
    return impl->engine->getDeviceManager().deviceManager;
}

juce::String EngineHost::describeAudioDevice() const
{
    auto* device = impl->engine->getDeviceManager().deviceManager.getCurrentAudioDevice();

    if (device == nullptr)
        return "No audio device";

    return device->getName()
         + " @ " + juce::String (juce::roundToInt (device->getCurrentSampleRate())) + " Hz"
         + " / " + juce::String (device->getCurrentBufferSizeSamples());
}

} // namespace aurora::engine
