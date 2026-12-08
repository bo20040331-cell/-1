// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include <memory>

namespace aurora::engine
{

/** Owns the single Tracktion Engine instance of the process.

    This is the only place in AURORA that creates a tracktion::Engine
    (AGENTS.md §12). The desktop app creates one EngineHost at start-up;
    the engine tests create one for the whole test run. Everything else
    reaches Tracktion through wrappers such as EditSession.

    No Tracktion type appears in this header: the engine is held behind an
    opaque Impl (src/EngineHostImpl.h) that only core/engine's .cpp files see. */
class EngineHost
{
public:
    EngineHost();
    ~EngineHost();

    EngineHost (const EngineHost&) = delete;
    EngineHost& operator= (const EngineHost&) = delete;

    /** Human-readable audio device status, e.g. "Speakers (Realtek) @ 48000 Hz / 512".
        Returns "No audio device" when none is open. */
    juce::String describeAudioDevice() const;

    /** The JUCE device manager Tracktion plays through: for the Audio Settings
        window and for listening to device changes. Tracktion saves the choice. */
    juce::AudioDeviceManager& getAudioDeviceManager() noexcept;

    /** Opaque; defined in src/EngineHostImpl.h. */
    struct Impl;

private:
    friend class EditSession;
    Impl& getImpl() noexcept { return *impl; }

    std::unique_ptr<Impl> impl;
};

} // namespace aurora::engine
