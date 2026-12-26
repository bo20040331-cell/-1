// SPDX-License-Identifier: AGPL-3.0-only
#include "MidiBandOutput.h"

namespace aurora::desktop
{
bool MidiBandOutput::open (const juce::String& identifier)
{
    close();
    auto port = juce::MidiOutput::openDevice (identifier);
    if (port == nullptr)
        return false;

    // Throw away what piled up while nothing was listening.
    while (tap.pop()) {}

    output = std::move (port);
    notesSent.store (0, std::memory_order_relaxed);
    startTimer (1);
    tap.setListening (true);
    return true;
}

void MidiBandOutput::close()
{
    tap.setListening (false);   // AURORA plays them again itself
    stopTimer();   // waits for a running callback to finish
    if (output != nullptr)
        silenceAll();
    output.reset();
}

void MidiBandOutput::sendOff (int channel, int note)
{
    output->sendMessageNow (juce::MidiMessage::noteOff (channel, note));
}

void MidiBandOutput::silenceAll()
{
    for (auto& p : pending)
        if (p.used)
        {
            sendOff (p.channel, p.note);
            p.used = false;
        }
    for (const int channel : { 1, 2, 3, 10 })
        output->sendMessageNow (juce::MidiMessage::allNotesOff (channel));
}

void MidiBandOutput::hiResTimerCallback()
{
    if (output == nullptr)
        return;

    const auto now = juce::Time::getMillisecondCounterHiRes();

    for (auto& p : pending)
        if (p.used && p.offAt <= now)
        {
            sendOff (p.channel, p.note);
            p.used = false;
        }

    while (const auto e = tap.pop())
    {
        const auto m = jam::toMidi (e->sound);

        // The same key again: let go of it first, so that it can sound anew.
        Pending* free = nullptr;
        Pending* soonest = nullptr;
        for (auto& p : pending)
        {
            if (p.used && p.channel == m.channel && p.note == m.note)
            {
                sendOff (p.channel, p.note);
                p.used = false;
            }
            if (! p.used && free == nullptr)
                free = &p;
            if (p.used && (soonest == nullptr || p.offAt < soonest->offAt))
                soonest = &p;
        }
        if (free == nullptr)   // too many at once: the one that would end first ends now
        {
            sendOff (soonest->channel, soonest->note);
            soonest->used = false;
            free = soonest;
        }

        output->sendMessageNow (juce::MidiMessage::noteOn (m.channel, m.note, (juce::uint8) m.velocity));
        *free = { m.channel, m.note, now + m.seconds * 1000.0, true };
        notesSent.fetch_add (1, std::memory_order_relaxed);
    }
}
} // namespace aurora::desktop
