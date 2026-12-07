// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <tracktion_engine/tracktion_engine.h>

#include <memory>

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

    tracktion::Engine& getEngine() noexcept { return *engine; }

    /** Human-readable audio device status, e.g. "Speakers (Realtek) @ 48000 Hz / 512".
        Returns "No audio device" when none is open. */
    juce::String describeAudioDevice() const;

private:
    std::unique_ptr<tracktion::Engine> engine;
};

/** Same text as EngineHost::describeAudioDevice(), for code that only has the Engine. */
juce::String describeAudioDevice (tracktion::Engine&);

} // namespace aurora::engine
