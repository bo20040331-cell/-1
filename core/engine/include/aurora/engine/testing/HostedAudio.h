// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/engine/EngineHost.h"

#include <juce_audio_basics/juce_audio_basics.h>

namespace aurora::engine::testing
{

/** FOR TESTS ONLY. Replaces the engine's audio device with a virtual one
    (Tracktion's HostedAudioDeviceInterface), so tests without a sound card
    can feed input audio and run the engine block by block, e.g. to record.

    While it exists the real audio device is closed. The destructor removes the
    virtual device again. At most one at a time, message thread only. */
class HostedAudio
{
public:
    HostedAudio (EngineHost&, double sampleRate, int blockSize, int numInputChannels);
    ~HostedAudio();

    HostedAudio (const HostedAudio&) = delete;
    HostedAudio& operator= (const HostedAudio&) = delete;

    /** Runs the engine for one block: `buffer` holds the input on entry and the
        output on return. Its size must be numInputChannels x blockSize. */
    void process (juce::AudioBuffer<float>& buffer);

    /** The same, and `midi` arrives on the MIDI input the virtual device
        offers (EditSession::getMidiInputs() lists it), as from a keyboard. */
    void process (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi);

    double getSampleRate() const noexcept   { return sampleRate; }
    int getBlockSize() const noexcept       { return blockSize; }

private:
    EngineHost& host;
    double sampleRate;
    int blockSize;
};

} // namespace aurora::engine::testing
