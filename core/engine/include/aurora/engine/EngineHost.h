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
    opaque Impl defined in EngineHost.cpp; EditSession reaches it through the
    private src/EngineHostImpl.h. */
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

    /** Opaque; defined in EngineHost.cpp. */
    struct Impl;

private:
    friend struct EngineHostAccess;   // core/engine internal, src/EngineHostImpl.h
    Impl& getImpl() noexcept { return *impl; }

    std::unique_ptr<Impl> impl;
};

} // namespace aurora::engine
