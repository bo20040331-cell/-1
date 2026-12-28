// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "aurora/jam/Harmony.h"
#include "aurora/jam/Players.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace aurora::jam
{
/** What you just played on the light instrument, for a player outside AURORA. */
struct YourPhrase
{
    Phrase phrase;               ///< sixteenth notes from its beginning
    std::uint32_t count = 0;     ///< goes up with each phrase
    int endStep = 0;             ///< when its last note ended, sixteenth notes since the accompaniment began
    double bpm = 92.0;
    Key key;
    int degree = 1;              ///< the chord underneath
    std::optional<ChordOf> chord {};   ///< by name, when it is known
    Style style = Style::own;
};

/** Lets one player outside AURORA (a program with a model) into the
    improvisation: it gets your phrases and gives back phrases that sound at
    once. Sound only: nothing here reaches the project.

    One audio thread, one message thread; fixed size, no locks, no allocation
    on the audio thread. Nobody is let in until the user invites. */
class GuestLink
{
public:
    // Message thread.
    void setInvited (bool) noexcept;
    bool isInvited() const noexcept          { return invited.load (std::memory_order_relaxed); }
    /** Your phrases, oldest first. */
    std::optional<YourPhrase> takeYours() noexcept   { return yours.pop(); }
    /** @return false: nobody is invited, the phrase is empty, or too many are waiting */
    bool answer (const Phrase&) noexcept;

    // Audio thread.
    void tellYours (const YourPhrase& p) noexcept    { if (isInvited()) (void) yours.push (p); }
    /** The newest answer; older ones that nobody heard are dropped. */
    std::optional<Phrase> takeAnswer() noexcept;

private:
    template <typename T, std::size_t size>
    class Ring
    {
    public:
        bool push (const T& v) noexcept
        {
            const auto w = write.load (std::memory_order_relaxed), next = (w + 1) % size;
            if (next == read.load (std::memory_order_acquire))
                return false;
            slots[w] = v;
            write.store (next, std::memory_order_release);
            return true;
        }
        std::optional<T> pop() noexcept
        {
            const auto r = read.load (std::memory_order_relaxed);
            if (r == write.load (std::memory_order_acquire))
                return std::nullopt;
            const auto v = slots[r];
            read.store ((r + 1) % size, std::memory_order_release);
            return v;
        }
    private:
        std::array<T, size> slots {};
        std::atomic<std::size_t> write { 0 }, read { 0 };
    };

    std::atomic<bool> invited { false };
    Ring<YourPhrase, 16> yours;
    Ring<Phrase, 4> answers;
};

/** "60:0:1 64:1:0.5": pitch:start:length in beats from the phrase's beginning. */
std::string phraseToText (const Phrase&);
/** The other way, to the nearest sixteenth. Empty with a reason in `error` when it
    cannot be read, is longer than four bars or has more notes than a phrase holds. */
Phrase phraseFromText (const std::string&, std::string& error);
} // namespace aurora::jam
