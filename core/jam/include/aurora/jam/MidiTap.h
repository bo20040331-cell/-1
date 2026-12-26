// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/jam/Players.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace aurora::jam
{
/** Which player a sound belongs to. */
Player playerOf (Sound::Kind) noexcept;

/** A sound as MIDI: channel 1..16, note and velocity 0..127, and how long it lasts.
    Drums on channel 10 (kick 36, snare 38, closed hat 42, General MIDI),
    piano on 1, bass on 2, strings and pad on 3. */
struct MidiNote
{
    int channel = 1, note = 60, velocity = 100;
    double seconds = 0.1;
};
MidiNote toMidi (const Sound&) noexcept;

/** Hands the players' sounds from the audio thread to whoever sends them out
    as MIDI. One writer (the audio thread), one reader. Fixed size, no locks,
    no allocation; when it is full the newest sounds are dropped and counted. */
class MidiTap
{
public:
    struct Event
    {
        Sound sound;
        double time = 0.0;   ///< seconds on the instrument's own clock
    };
    static constexpr std::size_t capacity = 512;

    /** Writer. @return false if it was full */
    bool push (const Sound& s, double time) noexcept
    {
        const auto w = writeIndex.load (std::memory_order_relaxed);
        const auto next = (w + 1) % capacity;
        if (next == readIndex.load (std::memory_order_acquire))
        {
            dropped.fetch_add (1, std::memory_order_relaxed);
            return false;
        }
        events[w] = { s, time };
        writeIndex.store (next, std::memory_order_release);
        return true;
    }

    /** Reader. */
    std::optional<Event> pop() noexcept
    {
        const auto r = readIndex.load (std::memory_order_relaxed);
        if (r == writeIndex.load (std::memory_order_acquire))
            return std::nullopt;
        const auto e = events[r];
        readIndex.store ((r + 1) % capacity, std::memory_order_release);
        return e;
    }

    /** Which players go out as MIDI, one bit each (1 << Player). Any thread. */
    void setSent (std::uint32_t mask) noexcept          { sent.store (mask, std::memory_order_relaxed); }
    std::uint32_t getSent() const noexcept              { return sent.load (std::memory_order_relaxed); }
    /** Whether a MIDI port is open at the other end. Without one nobody is sent,
        so nobody falls silent inside AURORA either. Any thread. */
    void setListening (bool l) noexcept                 { listening.store (l, std::memory_order_relaxed); }
    bool sends (Player p) const noexcept                { return listening.load (std::memory_order_relaxed) && ((getSent() >> (int) p) & 1u); }

    /** Whether a sent player stays silent inside AURORA, so that only the MIDI instrument sounds. */
    void setReplace (bool r) noexcept                   { replace.store (r, std::memory_order_relaxed); }
    bool replaces() const noexcept                      { return replace.load (std::memory_order_relaxed); }

    std::uint32_t getDropped() const noexcept           { return dropped.load (std::memory_order_relaxed); }

private:
    std::array<Event, capacity> events {};
    std::atomic<std::size_t> writeIndex { 0 }, readIndex { 0 };
    std::atomic<std::uint32_t> sent { 0 }, dropped { 0 };
    std::atomic<bool> replace { true }, listening { false };
};
} // namespace aurora::jam
