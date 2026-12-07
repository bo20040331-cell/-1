// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <tracktion_engine/tracktion_engine.h>

#include <memory>

namespace aurora::desktop
{

/** Owns the single Tracktion Engine instance for the application.

    M0a scope: create and tear down the engine and report the audio device
    it opened. No Edit, transport or playback yet (that is M1).
    Everything else in AURORA reaches Tracktion through wrappers like this
    one, never by creating its own engine. */
class EngineHost
{
public:
    EngineHost();
    ~EngineHost();

    EngineHost (const EngineHost&) = delete;
    EngineHost& operator= (const EngineHost&) = delete;

    tracktion::Engine& getEngine() noexcept { return *engine; }

    /** Human-readable audio device status, e.g. "Speakers (Realtek) @ 48000 Hz / 512".
        Returns "No audio device" when none could be opened. */
    juce::String describeAudioDevice() const;

private:
    std::unique_ptr<tracktion::Engine> engine;
};

} // namespace aurora::desktop
