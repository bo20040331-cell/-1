// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/jam/MidiTap.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <array>
#include <memory>

namespace aurora::desktop
{
/** Sends the light instrument's players out of a MIDI port, so that another
    instrument can play their notes: GarageBand on an iPad over network MIDI,
    a keyboard, another DAW.

    The audio thread only writes into the MidiTap. A 1 ms timer thread here
    reads it, sends note-ons at once and note-offs when each note is due.
    open() and close() belong to the message thread. */
class MidiBandOutput final : private juce::HighResolutionTimer
{
public:
    explicit MidiBandOutput (jam::MidiTap& t) : tap (t) {}
    ~MidiBandOutput() override { close(); }

    static juce::Array<juce::MidiDeviceInfo> devices()  { return juce::MidiOutput::getAvailableDevices(); }

    /** @return false if the port could not be opened; nothing is sent then */
    bool open (const juce::String& identifier);
    void close();
    bool isOpen() const noexcept                         { return output != nullptr; }
    juce::String getName() const                          { return output != nullptr ? output->getName() : juce::String(); }
    juce::String getIdentifier() const                    { return output != nullptr ? output->getIdentifier() : juce::String(); }

    /** For tests and the smoke test: notes sent since open(). */
    int getNotesSent() const noexcept                     { return notesSent.load (std::memory_order_relaxed); }

private:
    void hiResTimerCallback() override;
    void sendOff (int channel, int note);
    void silenceAll();

    struct Pending { int channel = 0, note = 0; double offAt = 0.0; bool used = false; };

    jam::MidiTap& tap;
    std::unique_ptr<juce::MidiOutput> output;
    std::array<Pending, 128> pending {};
    std::atomic<int> notesSent { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MidiBandOutput)
};
} // namespace aurora::desktop
