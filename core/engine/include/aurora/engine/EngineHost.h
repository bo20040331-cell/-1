// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include <memory>

// Tracktion types are only forward-declared in AURORA's public engine headers:
// code outside core/engine never includes Tracktion (AGENTS.md §12).
namespace tracktion { inline namespace engine { class Engine; class Edit; } }

namespace aurora::engine
{

/** Owns the single Tracktion Engine instance of the process.

    This is the only place in AURORA that creates a tracktion::Engine
    (AGENTS.md §12). The desktop app creates one EngineHost at start-up;
    the engine tests create one for the whole test run. Everything else
    reaches Tracktion through wrappers such as EditSession. */
class EngineHost
{
public:
    EngineHost();
    ~EngineHost();

    EngineHost (const EngineHost&) = delete;
    EngineHost& operator= (const EngineHost&) = delete;

    /** For core/engine only (EditSession). App code uses the functions below. */
    tracktion::Engine& getEngine() noexcept { return *engine; }

    /** Human-readable audio device status, e.g. "Speakers (Realtek) @ 48000 Hz / 512".
        Returns "No audio device" when none is open. */
    juce::String describeAudioDevice() const;

    /** The JUCE device manager Tracktion plays through: for the Audio Settings
        window and for listening to device changes. Tracktion saves the choice. */
    juce::AudioDeviceManager& getAudioDeviceManager() noexcept;

private:
    std::unique_ptr<tracktion::Engine> engine;
};

} // namespace aurora::engine
