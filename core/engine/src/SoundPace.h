// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>

namespace aurora::engine
{
/** Tells whether the sound device still waits for its loudspeaker.

    The playhead counts the samples the device asks for. When the output is gone
    (held by another program, removed, no channel), JUCE's Windows Audio device goes
    on asking, but without waiting: hundreds of times too fast and with no sound.

    Audio thread. No allocation, no locks. */
class SoundPace
{
public:
    void reset() noexcept                               { *this = {}; }

    /** One block was asked for. @param now seconds of a steady clock
        @return true while the device runs away */
    bool blockDone (double seconds, double now) noexcept
    {
        const auto passed = last < 0.0 ? 0.0 : std::max (0.0, now - last);
        last = now;
        // A device's own clock is never quite this one: a quarter faster is still forgiven.
        // After a hitch, drivers catch up on what they missed.
        ahead = std::clamp (ahead + seconds - 1.25 * passed, -catchUp, tooFar + 0.25);
        if (ahead > tooFar)
            away = true;
        else if (ahead <= 0.0)
            away = false;
        return away;
    }

    static constexpr double tooFar = 0.3;               ///< seconds of music too early
    static constexpr double catchUp = 0.5;

private:
    double last = -1.0, ahead = 0.0;
    bool away = false;
};
} // namespace aurora::engine
